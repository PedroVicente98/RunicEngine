// REN-6 (checkpoint 1, step 5, part 1): Godot's storage foundations. Dependency and DependencyTracker (an instance
// hears of a change or a deletion of what it depends on, and keeps only what it named in its last update), the
// framebuffer cache (one framebuffer per set of textures, views and passes, dropped when a texture it uses is freed)
// and the pipeline cache (one pipeline per vertex format, framebuffer format, wireframe, pass and boolean
// specialization).

#include "Device/RenderingDevice.hpp"
#include "Drivers/Vulkan/VulkanShaderContainer.hpp"
#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "RendererTestQuadShaders.hpp"
#include "Storage/FramebufferCacheRd.hpp"
#include "Storage/PipelineCacheRd.hpp"
#include "Storage/RendererUtilities.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

namespace {

// What a tracker heard, through its userdata.
struct Heard {
    std::vector<Dependency::DependencyChangedNotification> changes;
    std::vector<Core::Rid> deletions;
};

void TrackerFor(DependencyTracker &tracker, Heard &heard) {
    tracker.userdata = &heard;
    tracker.changedCallback = [](Dependency::DependencyChangedNotification notification, DependencyTracker *t) {
        static_cast<Heard *>(t->userdata)->changes.push_back(notification);
    };
    tracker.deletedCallback = [](const Core::Rid &rid, DependencyTracker *t) {
        static_cast<Heard *>(t->userdata)->deletions.push_back(rid);
    };
}

TextureId AttachmentTexture(RenderDevice &device, DataFormat format, TextureUsage usage) {
    constexpr std::uint32_t kSide = 4;
    TextureFormat textureFormat;
    textureFormat.format = format;
    textureFormat.width = kSide;
    textureFormat.height = kSide;
    textureFormat.usageBits = TextureUsageBits(usage);
    return device.TextureCreate(textureFormat, TextureView());
}

TextureId ColorTexture(RenderDevice &device) {
    return AttachmentTexture(device, DataFormat::R8G8B8A8Unorm, TextureUsage::ColorAttachment);
}

TextureId DepthTexture(RenderDevice &device) {
    return AttachmentTexture(device, DataFormat::D32Sfloat, TextureUsage::DepthStencilAttachment);
}

ShaderId CreateShader(RenderDevice &device, const BakedShader &baked) {
    const std::optional<BakedShaderSource> source = baked.Source();
    if (!source) {
        return {};
    }
    return device.ShaderCreateFromSpirv(source->stages, source->name);
}

} // namespace

TEST(StorageDependencies, ADependencyTellsItsTrackersOfAChange) {
    Dependency mesh;
    DependencyTracker first;
    DependencyTracker second;
    Heard heardFirst;
    Heard heardSecond;
    TrackerFor(first, heardFirst);
    TrackerFor(second, heardSecond);

    first.UpdateBegin();
    first.UpdateDependency(&mesh);
    first.UpdateEnd();
    second.UpdateBegin();
    second.UpdateDependency(&mesh);
    second.UpdateEnd();

    mesh.ChangedNotify(Dependency::DEPENDENCY_CHANGED_AABB);
    ASSERT_EQ(heardFirst.changes.size(), 1u);
    EXPECT_EQ(heardFirst.changes[0], Dependency::DEPENDENCY_CHANGED_AABB);
    ASSERT_EQ(heardSecond.changes.size(), 1u);
    EXPECT_EQ(heardSecond.changes[0], Dependency::DEPENDENCY_CHANGED_AABB);
    first.Clear();
    second.Clear();
}

TEST(StorageDependencies, AnUpdateKeepsOnlyTheDependenciesItNamed) {
    Dependency mesh;
    Dependency material;
    DependencyTracker tracker;
    Heard heard;
    TrackerFor(tracker, heard);

    tracker.UpdateBegin();
    tracker.UpdateDependency(&mesh);
    tracker.UpdateDependency(&material);
    tracker.UpdateEnd();

    // The next update names the mesh only: the material no longer reaches the tracker.
    tracker.UpdateBegin();
    tracker.UpdateDependency(&mesh);
    tracker.UpdateEnd();

    material.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MATERIAL);
    EXPECT_TRUE(heard.changes.empty());
    mesh.ChangedNotify(Dependency::DEPENDENCY_CHANGED_MESH);
    ASSERT_EQ(heard.changes.size(), 1u);
    EXPECT_EQ(heard.changes[0], Dependency::DEPENDENCY_CHANGED_MESH);
    tracker.Clear();
}

TEST(StorageDependencies, ADeletedDependencyTellsItsTrackersAndForgetsThem) {
    Dependency mesh;
    DependencyTracker tracker;
    Heard heard;
    TrackerFor(tracker, heard);
    tracker.UpdateBegin();
    tracker.UpdateDependency(&mesh);
    tracker.UpdateEnd();

    const Core::Rid meshRid = Core::Rid::FromUint64(7);
    mesh.DeletedNotify(meshRid);
    ASSERT_EQ(heard.deletions.size(), 1u);
    EXPECT_EQ(heard.deletions[0], meshRid);

    // Forgotten on both sides: a later change reaches nobody.
    mesh.ChangedNotify(Dependency::DEPENDENCY_CHANGED_AABB);
    EXPECT_TRUE(heard.changes.empty());
}

TEST(StorageDependencies, ATrackerLeavesItsDependenciesWhenDestroyed) {
    Dependency mesh;
    Heard heard;
    {
        DependencyTracker tracker;
        TrackerFor(tracker, heard);
        tracker.UpdateBegin();
        tracker.UpdateDependency(&mesh);
        tracker.UpdateEnd();
    }
    mesh.ChangedNotify(Dependency::DEPENDENCY_CHANGED_AABB);
    EXPECT_TRUE(heard.changes.empty());
}

TEST(FramebufferCacheRd, GivesOneFramebufferPerSetOfTextures) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    {
        FramebufferCacheRd cache(device.GetRenderingDevice());
        const TextureId color = ColorTexture(device);
        const TextureId depth = DepthTexture(device);
        ASSERT_TRUE(color && depth);

        const FramebufferId both = cache.GetCache(color, depth);
        ASSERT_TRUE(both);
        EXPECT_EQ(cache.GetCache(color, depth), both);
        // One view and no passes, asked three ways: the same entry.
        EXPECT_EQ(cache.GetCacheMultiview(kSingleView, color, depth), both);
        EXPECT_EQ(cache.GetCacheMultipass({color, depth}, {}), both);

        const FramebufferId colorOnly = cache.GetCache(color);
        ASSERT_TRUE(colorOnly);
        EXPECT_NE(colorOnly, both);

        // A pass of its own is another framebuffer, found again by the same pass.
        FramebufferPass pass;
        pass.colorAttachments = {0};
        pass.depthAttachment = 1;
        const FramebufferId withPass = cache.GetCacheMultipass({color, depth}, {pass});
        ASSERT_TRUE(withPass);
        EXPECT_NE(withPass, both);
        EXPECT_EQ(cache.GetCacheMultipass({color, depth}, {pass}), withPass);

        // Freeing the depth texture frees the framebuffers that use it, and the cache drops them.
        device.FreeRid(depth);
        EXPECT_FALSE(device.GetRenderingDevice().FramebufferIsValid(both));
        EXPECT_FALSE(device.GetRenderingDevice().FramebufferIsValid(withPass));
        EXPECT_EQ(cache.GetCache(color), colorOnly);
        const TextureId newDepth = DepthTexture(device);
        const FramebufferId again = cache.GetCache(color, newDepth);
        ASSERT_TRUE(again);
        EXPECT_TRUE(device.GetRenderingDevice().FramebufferIsValid(again));

        device.FreeRid(newDepth);
        device.FreeRid(color);
    }
    ExpectValidationClean(device);
}

TEST(PipelineCacheRd, GivesOnePipelinePerVersion) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    RenderingDevice &rd = device.GetRenderingDevice();

    const ShaderId shader = CreateShader(device, kTexturedQuad);
    const ShaderId twin = CreateShader(device, kTexturedQuad);
    ASSERT_TRUE(shader && twin);
    const TextureId color = ColorTexture(device);
    const TextureId depth = DepthTexture(device);
    const FramebufferId framebuffer = device.FramebufferCreate({color, depth});
    ASSERT_TRUE(framebuffer);
    const FramebufferFormatId framebufferFormat = device.FramebufferGetFormat(framebuffer);

    VertexAttribute position;
    position.binding = 0;
    position.location = 0;
    position.format = DataFormat::R32G32Sfloat;
    position.stride = 2 * sizeof(float);
    VertexAttribute uv = position;
    uv.binding = 1;
    uv.location = 1;
    const VertexFormatId vertexFormat = device.VertexFormatCreate({position, uv});
    ASSERT_NE(vertexFormat, kInvalidFormatId);
    {
        PipelineCacheRd cache;
        PipelineDepthStencilState depthState;
        depthState.enableDepthTest = true;
        cache.Setup(rd, shader, PrimitiveTopology::Triangles, PipelineRasterizationState(), PipelineMultisampleState(),
                    depthState, PipelineColorBlendState::CreateDisabled());
        EXPECT_EQ(cache.GetVertexInputMask(), 0b11u); // locations 0 and 1

        const RenderPipelineId plain = cache.GetRenderPipeline(vertexFormat, framebufferFormat);
        ASSERT_TRUE(plain);
        EXPECT_EQ(cache.GetRenderPipeline(vertexFormat, framebufferFormat), plain);

        const RenderPipelineId wireframe = cache.GetRenderPipeline(vertexFormat, framebufferFormat, true);
        ASSERT_TRUE(wireframe);
        EXPECT_NE(wireframe, plain);

        // The shader's boolean constant 0 set: a version of its own.
        const RenderPipelineId swapped =
            cache.GetRenderPipeline(vertexFormat, framebufferFormat, false, kFirstPass, 0b1u);
        ASSERT_TRUE(swapped);
        EXPECT_NE(swapped, plain);
        EXPECT_EQ(cache.GetRenderPipeline(vertexFormat, framebufferFormat, false, kFirstPass, 0b1u), swapped);

        // Another shader frees the versions made so far.
        cache.UpdateShader(twin);
        EXPECT_FALSE(rd.RenderPipelineIsValid(plain));
        EXPECT_FALSE(rd.RenderPipelineIsValid(swapped));
        const RenderPipelineId fromTwin = cache.GetRenderPipeline(vertexFormat, framebufferFormat);
        ASSERT_TRUE(fromTwin);

        // Cleared, the cache has no shader: no pipeline.
        cache.Clear();
        EXPECT_FALSE(rd.RenderPipelineIsValid(fromTwin));
        EXPECT_FALSE(cache.GetRenderPipeline(vertexFormat, framebufferFormat));
    }
    device.FreeRid(framebuffer);
    device.FreeRid(color);
    device.FreeRid(depth);
    device.FreeRid(shader);
    device.FreeRid(twin);
    ExpectValidationClean(device);
}
