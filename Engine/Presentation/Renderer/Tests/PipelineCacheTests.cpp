// REN-2: the pipeline cache is saved with a header naming the GPU and driver, loaded by the next
// device on the same GPU, and ignored (not fatal) when the file is not one this GPU can use.

#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "RendererTestComputeShaders.hpp"
#include "RendererTestShaders.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

std::filesystem::path CachePath(const std::string &name) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("runic_test_" + name);
    std::filesystem::remove(path);
    return path;
}

TestDevice MakeCachedDevice(const std::filesystem::path &path) {
    RenderDeviceSpec spec = TestDeviceSpec();
    spec.pipelineCachePath = path;
    auto created = RenderDevice::Create(spec);
    if (!created) {
        return {nullptr, created.GetError().message};
    }
    return {std::move(created).Value(), {}};
}

void CreateAPipeline(RenderDevice &device) {
    const ShaderId shader = device.CreateShader(*kScale.Spec());
    ASSERT_TRUE(shader);
    EXPECT_TRUE(device.CreateComputePipeline({shader, "engine:test_cached_pipeline"}));
}

} // namespace

TEST(PipelineCache, IsSavedAndLoadedByTheNextDevice) {
    const std::filesystem::path path = CachePath("pipeline_cache_roundtrip.bin");
    {
        TestDevice first = MakeCachedDevice(path);
        RUNIC_REQUIRE_TEST_DEVICE(first);
        EXPECT_EQ(first.device->Info().pipelineCacheBytesLoaded, 0u);
        CreateAPipeline(*first.device);
        ASSERT_TRUE(first.device->SavePipelineCache());
        ExpectValidationClean(*first.device);
    }
    ASSERT_TRUE(std::filesystem::exists(path));
    EXPECT_GT(std::filesystem::file_size(path), 0u);

    TestDevice second = MakeCachedDevice(path);
    RUNIC_REQUIRE_TEST_DEVICE(second);
    EXPECT_GT(second.device->Info().pipelineCacheBytesLoaded, 0u);
    CreateAPipeline(*second.device);
    ExpectValidationClean(*second.device);
    std::filesystem::remove(path);
}

TEST(PipelineCache, AForeignOrBrokenFileIsIgnored) {
    const std::filesystem::path path = CachePath("pipeline_cache_broken.bin");
    {
        std::ofstream file(path, std::ios::binary);
        file
            << "not a pipeline cache, but long enough to look like a header of one at a glance....";
    }
    TestDevice device = MakeCachedDevice(path);
    RUNIC_REQUIRE_TEST_DEVICE(device);
    EXPECT_EQ(device.device->Info().pipelineCacheBytesLoaded, 0u);
    CreateAPipeline(*device.device);
    ExpectValidationClean(*device.device);
    device.device.reset(); // saving at destruction replaces the broken file with a valid one

    TestDevice next = MakeCachedDevice(path);
    RUNIC_REQUIRE_TEST_DEVICE(next);
    EXPECT_GT(next.device->Info().pipelineCacheBytesLoaded, 0u);
    std::filesystem::remove(path);
}

TEST(PipelineCache, SavingWithoutAPathDoesNothing) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    EXPECT_TRUE(test.device->SavePipelineCache());
    EXPECT_EQ(test.device->Info().pipelineCacheBytesLoaded, 0u);
}
