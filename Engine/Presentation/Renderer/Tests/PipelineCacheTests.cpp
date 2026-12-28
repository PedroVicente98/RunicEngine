// REN-2: the pipeline cache is saved with a header naming the GPU and driver, loaded by the next
// device on the same GPU, and ignored (not fatal) when the file is not one this GPU can use. REN-6 (step 3): Godot's
// rules: only the device made for a window (Godot's main instance) keeps a cache, in the folder the program names
// (Godot's user://vulkan/), in a file named after the rendering method and the device; it is saved when the device
// closes, if pipelines were added since it was loaded.

#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "RendererTestComputeShaders.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

constexpr std::string_view kBrokenCache =
    "not a pipeline cache, but long enough to look like a header of one at a glance....";

std::filesystem::path CacheFolder(const std::string &name) {
    const std::filesystem::path path = std::filesystem::temp_directory_path() / ("runic_test_" + name);
    std::filesystem::remove_all(path);
    return path;
}

// The cache files the folder holds (Godot's pipelines.<method>.<device>.cache).
std::vector<std::filesystem::path> CacheFiles(const std::filesystem::path &folder) {
    std::vector<std::filesystem::path> files;
    std::error_code error;
    for (const auto &entry : std::filesystem::directory_iterator(folder, error)) {
        if (entry.path().extension() == ".cache") {
            files.push_back(entry.path());
        }
    }
    return files;
}

std::vector<char> ReadAll(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

class PipelineCache : public ::testing::Test {
  protected:
    std::unique_ptr<Runic::Window::Window> window;
    std::string skipReason;

    void SetUp() override {
        auto created = MakeOffscreenWindow("engine:test_pipeline_cache", 64, 64);
        if (!created) {
            skipReason = created.GetError().message;
            return;
        }
        window = std::move(created).Value();
    }

    TestDevice MakeCachedDevice(const std::filesystem::path &folder, bool withWindow = true) {
        RenderDeviceSpec spec = TestDeviceSpec(withWindow ? window.get() : nullptr);
        spec.pipelineCachePath = folder;
        auto created = RenderDevice::Create(spec);
        if (!created) {
            return {nullptr, created.GetError().message};
        }
        return {std::move(created).Value(), {}};
    }
};

void CreateAPipeline(RenderDevice &device) {
    const std::optional<BakedShaderSource> source = kScale.Source();
    ASSERT_TRUE(source.has_value());
    const ShaderId shader = device.ShaderCreateFromSpirv(source->stages, source->name);
    ASSERT_TRUE(shader);
    EXPECT_TRUE(device.ComputePipelineCreate(shader));
    device.FreeRid(shader); // its pipeline goes with it; the cache keeps what the driver put in it
}

} // namespace

TEST_F(PipelineCache, IsSavedAndLoadedByTheNextDevice) {
    if (!window) {
        GTEST_SKIP() << "no offscreen Vulkan window: " << skipReason;
    }
    const std::filesystem::path folder = CacheFolder("pipeline_cache_roundtrip");
    {
        TestDevice first = MakeCachedDevice(folder);
        RUNIC_REQUIRE_TEST_DEVICE(first);
        CreateAPipeline(*first.device);
        ExpectValidationClean(*first.device);
    } // finalize saves the cache: it grew
    const std::vector<std::filesystem::path> files = CacheFiles(folder);
    ASSERT_EQ(files.size(), 1u);
    EXPECT_EQ(files[0].filename().string().rfind("pipelines.forward_plus.", 0), 0u) << files[0];
    EXPECT_GT(std::filesystem::file_size(files[0]), 0u);
    const auto saved = std::filesystem::last_write_time(files[0]);
    const std::vector<char> savedBytes = ReadAll(files[0]);

    {
        TestDevice second = MakeCachedDevice(folder);
        RUNIC_REQUIRE_TEST_DEVICE(second);
        CreateAPipeline(*second.device); // already in the loaded cache: it does not grow
        ExpectValidationClean(*second.device);
    }
    // Loaded: nothing new to save, so the file was not written again.
    EXPECT_EQ(std::filesystem::last_write_time(files[0]), saved);
    EXPECT_EQ(ReadAll(files[0]), savedBytes);
    std::filesystem::remove_all(folder);
}

TEST_F(PipelineCache, AForeignOrBrokenFileIsIgnored) {
    if (!window) {
        GTEST_SKIP() << "no offscreen Vulkan window: " << skipReason;
    }
    const std::filesystem::path folder = CacheFolder("pipeline_cache_broken");
    {
        TestDevice first = MakeCachedDevice(folder);
        RUNIC_REQUIRE_TEST_DEVICE(first);
        CreateAPipeline(*first.device);
    }
    const std::vector<std::filesystem::path> files = CacheFiles(folder);
    ASSERT_EQ(files.size(), 1u);
    {
        std::ofstream file(files[0], std::ios::binary | std::ios::trunc);
        file << kBrokenCache;
    }
    {
        TestDevice device = MakeCachedDevice(folder);
        RUNIC_REQUIRE_TEST_DEVICE(device);
        CreateAPipeline(*device.device); // the broken file was ignored: the cache started empty and grows
        ExpectValidationClean(*device.device);
    } // saving at destruction replaces the broken file with a valid one
    const std::vector<char> replaced = ReadAll(files[0]);
    EXPECT_NE(std::string(replaced.begin(), replaced.end()), std::string(kBrokenCache));
    EXPECT_GT(replaced.size(), 0u);
    std::filesystem::remove_all(folder);
}

TEST_F(PipelineCache, OnlyAWindowsDeviceWithAFolderKeepsOne) {
    if (!window) {
        GTEST_SKIP() << "no offscreen Vulkan window: " << skipReason;
    }
    const std::filesystem::path folder = CacheFolder("pipeline_cache_none");
    {
        // A device without a window (Godot's local devices) keeps no cache, even with a folder.
        TestDevice offscreen = MakeCachedDevice(folder, false);
        RUNIC_REQUIRE_TEST_DEVICE(offscreen);
        CreateAPipeline(*offscreen.device);
    }
    EXPECT_TRUE(CacheFiles(folder).empty());
    {
        // A window's device without a folder: no file anywhere.
        TestDevice noFolder = MakeCachedDevice({});
        RUNIC_REQUIRE_TEST_DEVICE(noFolder);
        CreateAPipeline(*noFolder.device);
        ExpectValidationClean(*noFolder.device);
    }
    EXPECT_TRUE(CacheFiles(folder).empty());
    std::filesystem::remove_all(folder);
}
