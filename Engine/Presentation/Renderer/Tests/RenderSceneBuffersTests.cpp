// REN-6 (checkpoint 1, step 5, part 7): Godot's render scene buffers (storage_rd/render_scene_buffers_rd.cpp, with
// storage/render_scene_buffers.h and storage_rd/render_buffer_custom_data_rd.h) and scene data
// (storage_rd/render_scene_data_rd.cpp, with storage/render_scene_data.h).

#include "Device/RenderingDevice.hpp"
#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "Scene/SceneMath.hpp"
#include "Storage/FramebufferCacheRd.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/RenderSceneBuffersRd.hpp"
#include "Storage/RenderSceneDataRd.hpp"
#include "Storage/TextureStorage.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

namespace {

// What the buffers are built over, as the renderer builds them.
struct Storages {
    explicit Storages(RenderDevice &device)
        : framebuffers(device.GetRenderingDevice()), textures(device.GetRenderingDevice(), framebuffers),
          materials(device.GetRenderingDevice(), textures) {}
    FramebufferCacheRd framebuffers;
    TextureStorage textures;
    MaterialStorage materials;
};

// A render target of the size, as a viewport makes one.
Core::Rid NewRenderTarget(TextureStorage &textures, int width, int height) {
    const Core::Rid renderTarget = textures.RenderTargetCreate();
    textures.RenderTargetSetSize(renderTarget, width, height, 1);
    return renderTarget;
}

// RendererViewport::_configure_3d_render_buffers' configuration for a target of the size, with the viewport's defaults.
RenderSceneBuffersConfiguration ConfigFor(Core::Rid renderTarget, int width, int height) {
    RenderSceneBuffersConfiguration config;
    config.SetRenderTarget(renderTarget);
    config.SetInternalSize(Math::IVec2(width, height));
    config.SetTargetSize(Math::IVec2(width, height));
    config.SetViewCount(1);
    config.SetFsrSharpness(0.2f);
    return config;
}

// The forward renderer's buffers (RendererSceneRenderRD::render_buffers_create).
std::shared_ptr<RenderSceneBuffersRd> ForwardBuffers(RenderDevice &device, Storages &s) {
    auto buffers = std::make_shared<RenderSceneBuffersRd>(device.GetRenderingDevice(), s.textures, s.materials);
    buffers->SetCanBeStorage(true);
    buffers->SetMaxClusterElements(512);
    buffers->SetPreferredDataFormat(DataFormat::R16G16B16A16Sfloat);
    return buffers;
}

std::uint32_t Bits(TextureUsage usage) { return TextureUsageBits(usage); }

// Custom data that writes down what the buffers ask of it.
struct Recorder : RenderBufferCustomDataRd {
    Recorder(std::string recorderName, std::vector<std::string> &recorderLog)
        : name(std::move(recorderName)), log(recorderLog) {}
    void Configure(RenderSceneBuffersRd *renderBuffers) override {
        log.push_back("configure " + name);
        sawColor = renderBuffers->HasInternalTexture();
    }
    void FreeData() override { log.push_back("free " + name); }
    std::string name;
    std::vector<std::string> &log;
    bool sawColor = false;
};

} // namespace

TEST(RenderSceneBuffers, ConfigureMakesGodotsColorAndDepth) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        RenderingDevice &rd = test.device->GetRenderingDevice();
        const Core::Rid renderTarget = NewRenderTarget(s.textures, 64, 32);
        {
            std::shared_ptr<RenderSceneBuffersRd> buffers = ForwardBuffers(*test.device, s);
            const RenderSceneBuffersConfiguration config = ConfigFor(renderTarget, 64, 32);
            buffers->Configure(&config);

            EXPECT_EQ(buffers->GetRenderTarget(), renderTarget);
            EXPECT_EQ(buffers->GetInternalSize(), Math::IVec2(64, 32));
            EXPECT_EQ(buffers->GetTargetSize(), Math::IVec2(64, 32));
            EXPECT_EQ(buffers->GetViewCount(), 1u);
            EXPECT_EQ(buffers->GetMsaa3d(), RSE::VIEWPORT_MSAA_DISABLED);
            EXPECT_EQ(buffers->GetTextureSamples(), TextureSamples::Samples1);
            EXPECT_EQ(buffers->GetFsrSharpness(), 0.2f);
            EXPECT_EQ(buffers->GetBaseDataFormat(), DataFormat::R16G16B16A16Sfloat);
            EXPECT_EQ(buffers->GetLuminanceMultiplier(), 1.0f);

            // The color: the base format, sampled, a color and input attachment, storage (Forward+).
            ASSERT_TRUE(buffers->HasInternalTexture());
            const TextureId color = buffers->GetInternalTexture();
            ASSERT_TRUE(rd.TextureIsValid(color));
            const TextureFormat colorFormat = buffers->GetTextureFormat(kRbScopeBuffers, kRbTexColor);
            EXPECT_EQ(colorFormat.format, DataFormat::R16G16B16A16Sfloat);
            EXPECT_EQ(colorFormat.width, 64u);
            EXPECT_EQ(colorFormat.height, 32u);
            EXPECT_EQ(colorFormat.arrayLayers, 1u);
            EXPECT_EQ(colorFormat.textureType, TextureType::Texture2D);
            EXPECT_EQ(colorFormat.usageBits, Bits(TextureUsage::Sampling | TextureUsage::ColorAttachment |
                                                  TextureUsage::InputAttachment | TextureUsage::Storage));
            EXPECT_EQ(rd.TextureGetFormat(color).format, DataFormat::R16G16B16A16Sfloat);

            // The depth: D32 with stencil where the device takes it for the usage, else D24 with stencil.
            ASSERT_TRUE(buffers->HasDepthTexture());
            const TextureId depth = buffers->GetDepthTexture();
            ASSERT_TRUE(rd.TextureIsValid(depth));
            const TextureFormat depthFormat = buffers->GetTextureFormat(kRbScopeBuffers, kRbTexDepth);
            const std::uint32_t depthUsage = Bits(TextureUsage::Sampling | TextureUsage::DepthStencilAttachment);
            EXPECT_EQ(depthFormat.usageBits, depthUsage);
            const DataFormat expectedDepth =
                rd.TextureIsFormatSupportedForUsage(DataFormat::D32SfloatS8Uint, static_cast<TextureUsage>(depthUsage))
                    ? DataFormat::D32SfloatS8Uint
                    : DataFormat::D24UnormS8Uint;
            EXPECT_EQ(depthFormat.format, expectedDepth);

            // No MSAA, velocity, upscaled or blur textures until asked for.
            EXPECT_FALSE(buffers->HasTexture(kRbScopeBuffers, kRbTexColorMsaa));
            EXPECT_FALSE(buffers->HasTexture(kRbScopeBuffers, kRbTexDepthMsaa));
            EXPECT_FALSE(buffers->HasVelocityBuffer(false));
            EXPECT_FALSE(buffers->HasUpscaledTexture());
            EXPECT_FALSE(buffers->GetBackBufferTexture());

            // The samplers: the material storage's, with the viewport's mipmap bias (none).
            const MaterialStorage::Samplers samplers = buffers->GetSamplers();
            EXPECT_TRUE(samplers.IsValid());
            EXPECT_EQ(samplers.mipmapBias, 0.0f);

            // Configured again (a resized target), the textures are made again.
            const RenderSceneBuffersConfiguration bigger = ConfigFor(renderTarget, 128, 64);
            buffers->Configure(&bigger);
            EXPECT_FALSE(rd.TextureIsValid(color));
            EXPECT_EQ(buffers->GetTextureFormat(kRbScopeBuffers, kRbTexColor).width, 128u);
            EXPECT_EQ(buffers->GetTextureSliceSize(kRbScopeBuffers, kRbTexDepth, 0), Math::IVec2(128, 64));
        }
        s.textures.RenderTargetFree(renderTarget);
    }
}

TEST(RenderSceneBuffers, MsaaMakesDiscardableMultisampledTexturesAndResolvesToStorage) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        RenderingDevice &rd = test.device->GetRenderingDevice();
        const Core::Rid renderTarget = NewRenderTarget(s.textures, 32, 32);
        {
            std::shared_ptr<RenderSceneBuffersRd> buffers = ForwardBuffers(*test.device, s);
            RenderSceneBuffersConfiguration config = ConfigFor(renderTarget, 32, 32);
            config.SetMsaa3d(RSE::VIEWPORT_MSAA_4X);
            buffers->Configure(&config);

            // The device's nearest MSAA for the depth (Godot asks the depth format and usage).
            const RSE::ViewportMSAA nearest =
                RenderSceneBuffersRd::GetNearestSupportedMsaa3d(rd, RSE::VIEWPORT_MSAA_4X, true);
            ASSERT_EQ(buffers->GetMsaa3d(), nearest);
            if (nearest == RSE::VIEWPORT_MSAA_DISABLED) {
                GTEST_SKIP() << "the device has no multisampled depth";
            }
            EXPECT_EQ(buffers->GetTextureSamples(), RenderSceneBuffersRd::MsaaToSamples(nearest));

            // The resolved color can be copied to and is storage; the resolved depth is R32 (Forward+ resolves it in a
            // shader).
            EXPECT_EQ(buffers->GetTextureFormat(kRbScopeBuffers, kRbTexColor).usageBits,
                      Bits(TextureUsage::Sampling | TextureUsage::ColorAttachment | TextureUsage::InputAttachment |
                           TextureUsage::CanCopyTo | TextureUsage::Storage));
            const TextureFormat depth = buffers->GetTextureFormat(kRbScopeBuffers, kRbTexDepth);
            EXPECT_EQ(depth.format, DataFormat::R32Sfloat);
            EXPECT_EQ(depth.usageBits, Bits(TextureUsage::Sampling | TextureUsage::CanCopyTo | TextureUsage::Storage));

            // The multisampled ones are discardable and can be copied from.
            const TextureFormat colorMsaa = buffers->GetTextureFormat(kRbScopeBuffers, kRbTexColorMsaa);
            EXPECT_EQ(colorMsaa.samples, buffers->GetTextureSamples());
            EXPECT_TRUE(colorMsaa.isDiscardable);
            EXPECT_EQ(colorMsaa.usageBits, Bits(TextureUsage::Sampling | TextureUsage::ColorAttachment |
                                                TextureUsage::InputAttachment | TextureUsage::CanCopyFrom));
            const TextureFormat depthMsaa = buffers->GetTextureFormat(kRbScopeBuffers, kRbTexDepthMsaa);
            EXPECT_TRUE(depthMsaa.isDiscardable);
            EXPECT_EQ(depthMsaa.usageBits,
                      Bits(TextureUsage::Sampling | TextureUsage::DepthStencilAttachment | TextureUsage::CanCopyFrom));
            EXPECT_TRUE(rd.TextureIsValid(buffers->GetColorMsaa()));
            EXPECT_TRUE(rd.TextureIsValid(buffers->GetDepthMsaa()));

            // The extensions' getters find them.
            EXPECT_EQ(buffers->GetColorTexture(true), buffers->GetColorMsaa());
            EXPECT_EQ(buffers->GetDepthTextureInternal(true), buffers->GetDepthMsaa());

            // Velocity with MSAA: the resolved one and the multisampled one.
            buffers->EnsureVelocity();
            EXPECT_TRUE(buffers->HasVelocityBuffer(false));
            EXPECT_TRUE(buffers->HasVelocityBuffer(true));
            EXPECT_EQ(buffers->GetTextureFormat(kRbScopeBuffers, kRbTexVelocityMsaa).samples,
                      buffers->GetTextureSamples());
        }
        s.textures.RenderTargetFree(renderTarget);
    }
}

TEST(RenderSceneBuffers, SamplersTakeTheMipmapBiasOfTheAntialiasing) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        const Core::Rid renderTarget = NewRenderTarget(s.textures, 16, 16);
        {
            std::shared_ptr<RenderSceneBuffersRd> buffers = ForwardBuffers(*test.device, s);
            RenderSceneBuffersConfiguration config = ConfigFor(renderTarget, 16, 16);
            config.SetTextureMipmapBias(0.5f);
            config.SetUseTaa(true);
            config.SetScreenSpaceAa(RSE::VIEWPORT_SCREEN_SPACE_AA_FXAA);
            buffers->Configure(&config);
            // TAA takes 0.5 and FXAA 0.25 from the viewport's bias.
            EXPECT_FLOAT_EQ(buffers->GetSamplers().mipmapBias, 0.5f - 0.5f - 0.25f);

            config.SetUseTaa(false);
            config.SetScreenSpaceAa(RSE::VIEWPORT_SCREEN_SPACE_AA_DISABLED);
            config.SetScaling3dMode(RSE::VIEWPORT_SCALING_3D_MODE_FSR2);
            buffers->Configure(&config);
            // A temporal upscaler takes what TAA takes.
            EXPECT_FLOAT_EQ(buffers->GetSamplers().mipmapBias, 0.0f);

            // The setters that keep the textures make the samplers again.
            const TextureId color = buffers->GetInternalTexture();
            buffers->SetTextureMipmapBias(1.0f);
            EXPECT_FLOAT_EQ(buffers->GetSamplers().mipmapBias, 0.5f);
            buffers->SetAnisotropicFilteringLevel(RSE::VIEWPORT_ANISOTROPY_16X);
            EXPECT_EQ(buffers->GetSamplers().anisotropicFilteringLevel, RSE::VIEWPORT_ANISOTROPY_16X);
            buffers->SetFsrSharpness(0.7f);
            buffers->SetUseDebanding(true);
            EXPECT_EQ(buffers->GetFsrSharpness(), 0.7f);
            EXPECT_TRUE(buffers->GetUseDebanding());
            EXPECT_EQ(buffers->GetInternalTexture(), color);
        }
        s.textures.RenderTargetFree(renderTarget);
    }
}

TEST(RenderSceneBuffers, NamedTexturesSlicesAndContexts) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        RenderingDevice &rd = test.device->GetRenderingDevice();
        const Core::Rid renderTarget = NewRenderTarget(s.textures, 64, 64);
        {
            std::shared_ptr<RenderSceneBuffersRd> buffers = ForwardBuffers(*test.device, s);
            const RenderSceneBuffersConfiguration config = ConfigFor(renderTarget, 64, 64);
            buffers->Configure(&config);

            // A texture with the default size, layers and mipmaps takes the buffers' (and 0 mipmaps is one).
            const std::uint32_t usage = Bits(TextureUsage::Sampling | TextureUsage::Storage);
            const TextureId plain = buffers->CreateTexture("engine:test_effect", "plain", DataFormat::R8G8B8A8Unorm,
                                                           usage, TextureSamples::Samples1, Math::IVec2(0, 0), 0, 0);
            ASSERT_TRUE(rd.TextureIsValid(plain));
            const TextureFormat plainFormat = buffers->GetTextureFormat("engine:test_effect", "plain");
            EXPECT_EQ(plainFormat.width, 64u);
            EXPECT_EQ(plainFormat.arrayLayers, 1u);
            EXPECT_EQ(plainFormat.mipmaps, 1u);
            // Made again by name, it is the same texture.
            EXPECT_EQ(buffers->CreateTexture("engine:test_effect", "plain", DataFormat::R32Sfloat, usage), plain);

            // A mipmapped array: the whole of it is the texture, a slice its own shared texture, asked once.
            const TextureId chain =
                buffers->CreateTexture("engine:test_effect", "chain", DataFormat::R16G16B16A16Sfloat, usage,
                                       TextureSamples::Samples1, Math::IVec2(40, 10), 2, 4);
            ASSERT_TRUE(rd.TextureIsValid(chain));
            EXPECT_EQ(buffers->GetTextureFormat("engine:test_effect", "chain").textureType,
                      TextureType::Texture2DArray);
            EXPECT_EQ(buffers->GetTextureSlice("engine:test_effect", "chain", 0, 0, 2, 4), chain);
            const TextureId mip2 = buffers->GetTextureSlice("engine:test_effect", "chain", 1, 2);
            ASSERT_TRUE(rd.TextureIsValid(mip2));
            EXPECT_NE(mip2, chain);
            EXPECT_TRUE(rd.TextureIsShared(mip2));
            EXPECT_EQ(buffers->GetTextureSlice("engine:test_effect", "chain", 1, 2), mip2);
            // The sizes halve to one.
            EXPECT_EQ(buffers->GetTextureSliceSize("engine:test_effect", "chain", 0), Math::IVec2(40, 10));
            EXPECT_EQ(buffers->GetTextureSliceSize("engine:test_effect", "chain", 2), Math::IVec2(10, 2));
            EXPECT_EQ(buffers->GetTextureSliceSize("engine:test_effect", "chain", 3), Math::IVec2(5, 1));
            // A view of a slice is its own.
            TextureView alpha;
            alpha.swizzleR = TextureSwizzle::A;
            const TextureId alphaMip2 = buffers->GetTextureSliceView("engine:test_effect", "chain", 1, 2, 1, 1, alpha);
            EXPECT_TRUE(rd.TextureIsValid(alphaMip2));
            EXPECT_NE(alphaMip2, mip2);

            // What Godot refuses.
            EXPECT_FALSE(buffers->GetTextureSlice("engine:test_effect", "chain", 2, 0));       // past the layers
            EXPECT_FALSE(buffers->GetTextureSlice("engine:test_effect", "chain", 0, 3, 1, 2)); // past the mipmaps
            EXPECT_FALSE(buffers->GetTextureSlice("engine:test_effect", "chain", 0, 0, 0));    // no layers
            EXPECT_FALSE(buffers->GetTexture("engine:test_effect", "missing"));
            EXPECT_FALSE(buffers->HasTexture("engine:test_other", "plain"));

            // Clearing a context frees its textures and their slices, and leaves the others.
            const TextureId other = buffers->CreateTexture("engine:test_other", "plain", DataFormat::R8Unorm, usage);
            buffers->ClearContext("engine:test_effect");
            EXPECT_FALSE(buffers->HasTexture("engine:test_effect", "plain"));
            EXPECT_FALSE(buffers->HasTexture("engine:test_effect", "chain"));
            EXPECT_FALSE(rd.TextureIsValid(plain));
            EXPECT_FALSE(rd.TextureIsValid(chain));
            EXPECT_FALSE(rd.TextureIsValid(mip2));
            EXPECT_TRUE(buffers->HasTexture("engine:test_other", "plain"));
            EXPECT_TRUE(rd.TextureIsValid(other));
            EXPECT_TRUE(buffers->HasInternalTexture());

            // The reactive mask is the color's alpha.
            const TextureId reactive = buffers->GetInternalTextureReactive(0);
            EXPECT_TRUE(rd.TextureIsValid(reactive));
            EXPECT_NE(reactive, buffers->GetInternalTexture());
        }
        s.textures.RenderTargetFree(renderTarget);
    }
}

TEST(RenderSceneBuffers, AViewIsSizedAndGoesWithTheTextureItViews) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        RenderingDevice &rd = test.device->GetRenderingDevice();
        const Core::Rid renderTarget = NewRenderTarget(s.textures, 16, 8);
        {
            std::shared_ptr<RenderSceneBuffersRd> buffers = ForwardBuffers(*test.device, s);
            const RenderSceneBuffersConfiguration config = ConfigFor(renderTarget, 16, 8);
            buffers->Configure(&config);

            TextureFormat format;
            format.format = DataFormat::R8G8B8A8Unorm;
            format.width = 16;
            format.height = 8;
            format.usageBits = Bits(TextureUsage::Sampling | TextureUsage::ColorAttachment);
            format.shareableFormats = {DataFormat::R8G8B8A8Unorm, DataFormat::R8G8B8A8Srgb};
            const TextureId texture = buffers->CreateTextureFromFormat("engine:test_effect", "linear", format);
            TextureView srgb;
            srgb.format = DataFormat::R8G8B8A8Srgb;
            const TextureId view = buffers->CreateTextureView("engine:test_effect", "linear", "srgb", srgb);
            ASSERT_TRUE(rd.TextureIsValid(view));
            EXPECT_TRUE(rd.TextureIsShared(view));
            EXPECT_NE(view, texture);
            EXPECT_EQ(buffers->GetTexture("engine:test_effect", "srgb"), view);
            EXPECT_EQ(buffers->CreateTextureView("engine:test_effect", "linear", "srgb", srgb), view);
            // P64: the view has its sizes (Godot sized the texture again and crashed asking the view's).
            EXPECT_EQ(buffers->GetTextureSliceSize("engine:test_effect", "srgb", 0), Math::IVec2(16, 8));
            // A view of a texture the buffers do not have is refused.
            EXPECT_FALSE(buffers->CreateTextureView("engine:test_effect", "missing", "view"));

            // P65, kept: freeing the context frees the texture, and the view with it; Godot then frees the view
            // again, which the device reports as an invalid ID.
            buffers->ClearContext("engine:test_effect");
            EXPECT_FALSE(rd.TextureIsValid(texture));
            EXPECT_FALSE(rd.TextureIsValid(view));
            EXPECT_FALSE(buffers->HasTexture("engine:test_effect", "srgb"));
        }
        s.textures.RenderTargetFree(renderTarget);
    }
}

TEST(RenderSceneBuffers, BlurTexturesAndWeightBuffers) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        RenderingDevice &rd = test.device->GetRenderingDevice();
        const Core::Rid renderTarget = NewRenderTarget(s.textures, 64, 32);
        {
            // Forward+: storage blur textures, a full mipmap chain and a half size one with one mipmap less.
            std::shared_ptr<RenderSceneBuffersRd> buffers = ForwardBuffers(*test.device, s);
            const RenderSceneBuffersConfiguration config = ConfigFor(renderTarget, 64, 32);
            buffers->Configure(&config);
            buffers->AllocateBlurTextures();
            const TextureFormat blur0 = buffers->GetTextureFormat(kRbScopeBuffers, kRbTexBlur0);
            const TextureFormat blur1 = buffers->GetTextureFormat(kRbScopeBuffers, kRbTexBlur1);
            // Godot's required mipmaps for 64x32 (6, the base not counted) are the chain's count: 64x32 to 2x1.
            EXPECT_EQ(blur0.mipmaps, 6u);
            EXPECT_EQ(blur1.mipmaps, 5u);
            EXPECT_EQ(blur1.width, 32u);
            EXPECT_EQ(blur1.height, 16u);
            EXPECT_EQ(blur0.usageBits, Bits(TextureUsage::Sampling | TextureUsage::CanCopyTo | TextureUsage::Storage));
            EXPECT_FALSE(buffers->weightBuffers[0].weight);
            // The back buffer is the blur texture when there is no back color.
            EXPECT_EQ(buffers->GetBackBufferTexture(), buffers->GetTexture(kRbScopeBuffers, kRbTexBlur0));
            const TextureId first = buffers->GetTexture(kRbScopeBuffers, kRbTexBlur0);
            buffers->AllocateBlurTextures();
            EXPECT_EQ(buffers->GetTexture(kRbScopeBuffers, kRbTexBlur0), first);
        }
        {
            // Raster: color attachments and four weight buffers, two full size and two half size.
            auto buffers = std::make_shared<RenderSceneBuffersRd>(rd, s.textures, s.materials);
            buffers->SetCanBeStorage(false);
            buffers->SetPreferredDataFormat(DataFormat::R16G16B16A16Sfloat);
            const RenderSceneBuffersConfiguration config = ConfigFor(renderTarget, 64, 32);
            buffers->Configure(&config);
            EXPECT_EQ(buffers->GetLuminanceMultiplier(), 2.0f);
            buffers->AllocateBlurTextures();
            EXPECT_EQ(buffers->GetTextureFormat(kRbScopeBuffers, kRbTexBlur0).usageBits,
                      Bits(TextureUsage::Sampling | TextureUsage::CanCopyTo | TextureUsage::ColorAttachment));
            const std::uint32_t widths[] = {64, 64, 32, 32};
            for (std::size_t i = 0; i < RenderSceneBuffersRd::kWeightBufferCount; i++) {
                const RenderSceneBuffersRd::WeightBuffers &weight = buffers->weightBuffers[i];
                ASSERT_TRUE(rd.TextureIsValid(weight.weight)) << i;
                EXPECT_EQ(rd.TextureGetFormat(weight.weight).format, DataFormat::R16Sfloat);
                EXPECT_EQ(rd.TextureGetFormat(weight.weight).width, widths[i]) << i;
                EXPECT_TRUE(weight.fb) << i;
            }
            const TextureId weight = buffers->weightBuffers[3].weight;
            buffers->Cleanup();
            EXPECT_FALSE(buffers->weightBuffers[3].weight);
            EXPECT_FALSE(rd.TextureIsValid(weight));
        }
        s.textures.RenderTargetFree(renderTarget);
    }
}

TEST(RenderSceneBuffers, CustomDataIsConfiguredAndFreedInItsOrder) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        const Core::Rid renderTarget = NewRenderTarget(s.textures, 8, 8);
        std::vector<std::string> log;
        {
            std::shared_ptr<RenderSceneBuffersRd> buffers = ForwardBuffers(*test.device, s);
            auto second = std::make_shared<Recorder>("second", log);
            buffers->SetCustomData("engine:test_second", second);
            buffers->SetCustomData("engine:test_first", std::make_shared<Recorder>("first", log));
            buffers->SetCustomData("engine:test_third", std::make_shared<Recorder>("third", log));
            EXPECT_TRUE(buffers->HasCustomData("engine:test_first"));
            EXPECT_EQ(buffers->GetCustomData("engine:test_second"), second);
            // Set again, a name keeps its place.
            buffers->SetCustomData("engine:test_second", second);
            // Set to nothing, it leaves.
            buffers->SetCustomData("engine:test_third", nullptr);
            EXPECT_FALSE(buffers->HasCustomData("engine:test_third"));
            EXPECT_FALSE(buffers->GetCustomData("engine:test_missing"));

            const RenderSceneBuffersConfiguration config = ConfigFor(renderTarget, 8, 8);
            buffers->Configure(&config);
            // Configuring frees the data (cleanup), then configures it once the textures are made.
            EXPECT_EQ(log,
                      (std::vector<std::string>{"free second", "free first", "configure second", "configure first"}));
            EXPECT_TRUE(second->sawColor);
            log.clear();
            buffers->ConfigureForReflections(Math::IVec2(16, 16));
            EXPECT_EQ(log,
                      (std::vector<std::string>{"free second", "free first", "configure second", "configure first"}));
            EXPECT_FALSE(second->sawColor); // a reflection's buffers have no textures of their own here
            EXPECT_TRUE(buffers->GetRenderTarget().IsNull());
            EXPECT_EQ(buffers->GetInternalSize(), Math::IVec2(16, 16));
            EXPECT_FALSE(buffers->HasDepthTexture());
            EXPECT_FALSE(buffers->GetDepthTexture());
            log.clear();
        }
        // Destroyed, the buffers free the data once more and let it go.
        EXPECT_EQ(log, (std::vector<std::string>{"free second", "free first"}));
        s.textures.RenderTargetFree(renderTarget);
    }
}

TEST(RenderSceneBuffers, TheRenderTargetsOverridesComeFirst) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages s(*test.device);
        RenderingDevice &rd = test.device->GetRenderingDevice();
        const Core::Rid renderTarget = NewRenderTarget(s.textures, 16, 16);
        TextureFormat depthFormat;
        depthFormat.format = DataFormat::D32Sfloat;
        depthFormat.width = 16;
        depthFormat.height = 16;
        depthFormat.usageBits = Bits(TextureUsage::Sampling | TextureUsage::DepthStencilAttachment);
        const TextureId overrideDepth = rd.TextureCreate(depthFormat, TextureView());
        TextureFormat velocityFormat;
        velocityFormat.format = DataFormat::R16G16Sfloat;
        velocityFormat.width = 16;
        velocityFormat.height = 16;
        velocityFormat.usageBits = Bits(TextureUsage::Sampling | TextureUsage::ColorAttachment);
        const TextureId overrideVelocity = rd.TextureCreate(velocityFormat, TextureView());
        {
            std::shared_ptr<RenderSceneBuffersRd> buffers = ForwardBuffers(*test.device, s);
            const RenderSceneBuffersConfiguration config = ConfigFor(renderTarget, 16, 16);
            buffers->Configure(&config);
            const TextureId ownDepth = buffers->GetTexture(kRbScopeBuffers, kRbTexDepth);
            EXPECT_EQ(buffers->GetDepthTexture(), ownDepth);
            EXPECT_EQ(buffers->GetDepthTexture(0), ownDepth);
            EXPECT_EQ(buffers->GetDepthLayer(0), ownDepth);
            EXPECT_FALSE(buffers->GetVelocityTexture());
            EXPECT_FALSE(buffers->GetVelocityDepthBuffer());

            s.textures.RenderTargetSetOverride(renderTarget, TextureId(), overrideDepth, overrideVelocity, TextureId());
            EXPECT_TRUE(buffers->HasDepthTexture());
            EXPECT_EQ(buffers->GetDepthTexture(), overrideDepth);
            EXPECT_EQ(buffers->GetDepthTextureInternal(), overrideDepth);
            EXPECT_TRUE(buffers->HasVelocityBuffer(false));
            EXPECT_EQ(buffers->GetVelocityBuffer(false), overrideVelocity);
            EXPECT_EQ(buffers->GetVelocityTexture(), overrideVelocity);
            EXPECT_FALSE(buffers->HasVelocityBuffer(true));

            s.textures.RenderTargetSetOverride(renderTarget, TextureId(), TextureId(), TextureId(), TextureId());
            buffers->EnsureVelocity();
            const TextureFormat velocity = buffers->GetTextureFormat(kRbScopeBuffers, kRbTexVelocity);
            EXPECT_EQ(velocity.format, DataFormat::R16G16Sfloat);
            EXPECT_EQ(buffers->GetVelocityBuffer(false), buffers->GetTexture(kRbScopeBuffers, kRbTexVelocity));
            EXPECT_EQ(buffers->GetVelocityLayer(0), buffers->GetVelocityBuffer(false));

            // The upscaled texture is the target's size.
            buffers->EnsureUpscaled();
            EXPECT_TRUE(buffers->HasUpscaledTexture());
            EXPECT_EQ(buffers->GetTextureFormat(kRbScopeBuffers, kRbTexColorUpscaled).usageBits,
                      Bits(TextureUsage::Sampling | TextureUsage::Storage | TextureUsage::ColorAttachment |
                           TextureUsage::InputAttachment));
        }
        rd.FreeRid(overrideVelocity);
        rd.FreeRid(overrideDepth);
        s.textures.RenderTargetFree(renderTarget);
    }
}

TEST(RenderSceneBuffers, UsageBitsAndFormatsAreGodots) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderingDevice &rd = test.device->GetRenderingDevice();
    const std::uint32_t colorBase =
        Bits(TextureUsage::Sampling | TextureUsage::ColorAttachment | TextureUsage::InputAttachment);
    EXPECT_EQ(RenderSceneBuffersRd::GetColorUsageBits(false, false, false), colorBase);
    EXPECT_EQ(RenderSceneBuffersRd::GetColorUsageBits(false, true, true), colorBase | Bits(TextureUsage::CanCopyFrom));
    EXPECT_EQ(RenderSceneBuffersRd::GetColorUsageBits(true, false, false), colorBase | Bits(TextureUsage::CanCopyTo));
    EXPECT_EQ(RenderSceneBuffersRd::GetVelocityUsageBits(true, false, true),
              RenderSceneBuffersRd::GetColorUsageBits(true, false, true));
    EXPECT_EQ(RenderSceneBuffersRd::GetVelocityFormat(), DataFormat::R16G16Sfloat);
    EXPECT_EQ(RenderSceneBuffersRd::GetVrsUsageBits(), Bits(TextureUsage::ColorAttachment | TextureUsage::Sampling |
                                                            TextureUsage::Storage | TextureUsage::VrsAttachment));
    EXPECT_EQ(RenderSceneBuffersRd::GetVrsFormat(rd), rd.VrsGetFormat());
    // A resolved depth: R32 for Forward+ (storage), and for raster where the device has no depth resolve.
    EXPECT_EQ(RenderSceneBuffersRd::GetDepthFormat(rd, true, false, true), DataFormat::R32Sfloat);
    if (rd.HasFeature(Feature::FramebufferDepthResolve)) {
        EXPECT_EQ(RenderSceneBuffersRd::GetDepthUsageBits(rd, true, false, false),
                  Bits(TextureUsage::Sampling | TextureUsage::CanCopyTo | TextureUsage::DepthResolveAttachment));
        EXPECT_NE(RenderSceneBuffersRd::GetDepthFormat(rd, true, false, false), DataFormat::R32Sfloat);
    } else {
        EXPECT_EQ(RenderSceneBuffersRd::GetDepthFormat(rd, true, false, false), DataFormat::R32Sfloat);
    }
    EXPECT_EQ(RenderSceneBuffersRd::GetDepthUsageBits(rd, true, false, true),
              Bits(TextureUsage::Sampling | TextureUsage::CanCopyTo | TextureUsage::Storage));
    EXPECT_EQ(RenderSceneBuffersRd::GetNearestSupportedMsaa3d(rd, RSE::VIEWPORT_MSAA_DISABLED, true),
              RSE::VIEWPORT_MSAA_DISABLED);
    EXPECT_EQ(RenderSceneBuffersRd::SamplesToMsaa(RenderSceneBuffersRd::MsaaToSamples(RSE::VIEWPORT_MSAA_8X)),
              RSE::VIEWPORT_MSAA_8X);
}

TEST(RenderSceneData, CameraAndViewsTakeTheDepthCorrectionAndTheJitter) {
    RenderSceneDataRd data;
    data.camProjection = Perspective(70.0f, 1.5f, 0.1f, 100.0f);
    data.camTransform = Math::Mat4(1.0f);
    data.camTransform[3] = Math::Vec4(1.0f, 2.0f, 3.0f, 1.0f);
    data.flipY = true;
    data.taaJitter = Math::Vec2(0.25f, -0.5f);
    data.viewCount = 2;
    data.viewProjection[1] = Orthogonal(-1.0f, 1.0f, -1.0f, 1.0f, 0.5f, 10.0f);
    data.viewEyeOffset[1] = Math::Vec3(0.03f, 0.0f, 0.0f);

    Math::Mat4 correction = DepthCorrection(true);
    correction[3][0] += 0.25f;
    correction[3][1] += -0.5f;
    const Math::Mat4 expected = correction * data.camProjection;
    const Math::Mat4 projection = data.GetCamProjection();
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            EXPECT_FLOAT_EQ(projection[c][r], expected[c][r]) << c << "," << r;
        }
    }
    EXPECT_EQ(data.GetCamTransform(), data.camTransform);
    EXPECT_EQ(data.GetViewCount(), 2u);
    EXPECT_EQ(data.GetViewEyeOffset(1), Math::Vec3(0.03f, 0.0f, 0.0f));
    const Math::Mat4 view = data.GetViewProjection(1);
    const Math::Mat4 expectedView = correction * data.viewProjection[1];
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            EXPECT_FLOAT_EQ(view[c][r], expectedView[c][r]) << c << "," << r;
        }
    }
    // Past the views, Godot's defaults.
    EXPECT_EQ(data.GetViewEyeOffset(2), Math::Vec3(0.0f));
    EXPECT_EQ(data.GetViewProjection(2), Math::Mat4(1.0f));
}

TEST(RenderSceneData, TheUniformBufferHoldsThisFrameAndThePrevious) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderingDevice &rd = test.device->GetRenderingDevice();
    EXPECT_EQ(RenderSceneDataRd::GetUniformBufferSizeBytes(), 2u * 2864u);
    RenderSceneDataRd data;
    const BufferId buffer = data.CreateUniformBuffer(rd);
    ASSERT_TRUE(buffer);
    EXPECT_FALSE(data.GetUniformBuffer()); // update_ubo (step 6) records the buffer it loads
    rd.FreeRid(buffer);
}
