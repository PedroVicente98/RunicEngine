// REN-6: Godot's ShaderRD: a template's variants and groups compiled per version, placeholders for a group not yet
// enabled, the native source code, Godot's cache file on disk, and the compiles on the device's worker pool.

#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "Shaders/ShaderRd.hpp"
#include "WorkerPool.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

namespace {

// A compute template in Godot's .glsl format: it writes 1, or 2 with the second variant's define, plus what its code
// section adds.
constexpr const char *kComputeTemplate = R"(#[compute]

#version 450

#VERSION_DEFINES

layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;

layout(set = 0, binding = 0, std430) restrict writeonly buffer Result {
    uint value;
}
result;

#GLOBALS

void main() {
    uint value = 1u;
#ifdef ENGINE_TEST_VARIANT_B
    value = 2u;
#endif
#CODE : COMPUTE
    result.value = value;
}
)";

constexpr const char *kVariantB = "\n#define ENGINE_TEST_VARIANT_B\n";

RdShaderCode ComputeCode(const char *text = kComputeTemplate) {
    RdShaderCode code;
    ShaderDiagnostic diagnostic;
    const ShaderStatus status = BuildRdShaderCode(
        {"engine/test_compute.glsl", text},
        [](std::string_view, std::string_view) -> std::optional<ShaderSource> { return std::nullopt; }, code,
        diagnostic);
    EXPECT_EQ(status, ShaderStatus::Ok) << diagnostic.message;
    return code;
}

using CodeSections = std::unordered_map<std::string, std::string>;

// The value a shader of the template writes.
std::uint32_t RunAndRead(RenderDevice &device, ShaderId shader) {
    BufferId buffer = device.StorageBufferCreate(sizeof(std::uint32_t));
    EXPECT_TRUE(buffer);
    ComputePipelineId pipeline = device.ComputePipelineCreate(shader);
    EXPECT_TRUE(pipeline);
    Uniform uniform;
    uniform.binding = 0;
    uniform.uniformType = UniformType::StorageBuffer;
    uniform.AppendId(buffer);
    const UniformSetId set = device.UniformSetCreate(SpanOfOne(uniform), shader, 0);
    EXPECT_TRUE(set);
    const ComputeListId list = device.ComputeListBegin();
    device.ComputeListBindComputePipeline(list, pipeline);
    device.ComputeListBindUniformSet(list, set, 0);
    device.ComputeListDispatch(list, 1, 1, 1);
    device.ComputeListEnd();
    const std::vector<std::byte> bytes = BufferBytes(device, buffer);
    std::uint32_t value = 0;
    std::memcpy(&value, bytes.data(), sizeof(value));
    FreeRidIfValid(device, buffer); // its set goes with it
    FreeRidIfValid(device, pipeline);
    return value;
}

// Sets the cache folder for one test and clears it after: the folder is a static of ShaderRD, as Godot's is.
class ScopedShaderCache {
  public:
    explicit ScopedShaderCache(const std::filesystem::path &dir) : m_Dir(dir) {
        std::filesystem::remove_all(m_Dir);
        std::filesystem::create_directories(m_Dir);
        ShaderRd::SetShaderCacheUserDir(m_Dir.string());
    }
    ~ScopedShaderCache() {
        ShaderRd::SetShaderCacheUserDir({});
        std::filesystem::remove_all(m_Dir);
    }

  private:
    std::filesystem::path m_Dir;
};

std::vector<std::uint8_t> ReadBytes(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

std::uint32_t WordAt(const std::vector<std::uint8_t> &bytes, std::size_t offset) {
    std::uint32_t word = 0;
    std::memcpy(&word, bytes.data() + offset, sizeof(word));
    return word;
}

} // namespace

TEST(ShaderRd, TheCacheFileIsGodots) {
    // "GDSC", the format's version, the variant count, then each variant's size and bytes (0 for a variant without
    // data): Godot's _save_shader_cache_bytes.
    const std::vector<std::vector<std::uint8_t>> data{{1, 2, 3}, {9}, {}};
    const std::vector<std::uint8_t> bytes = ShaderRd::SaveShaderCacheBytes({0, 2}, data);
    ASSERT_EQ(bytes.size(), 4u + 4u + 4u + (4u + 3u) + 4u);
    EXPECT_EQ(std::string(reinterpret_cast<const char *>(bytes.data()), 4), "GDSC");
    EXPECT_EQ(WordAt(bytes, 4), 4u);
    EXPECT_EQ(WordAt(bytes, 8), 2u);
    EXPECT_EQ(WordAt(bytes, 12), 3u);
    EXPECT_EQ(bytes[16], 1);
    EXPECT_EQ(bytes[17], 2);
    EXPECT_EQ(bytes[18], 3);
    EXPECT_EQ(WordAt(bytes, 19), 0u);
}

TEST(ShaderRd, EachVariantCompilesAndRuns) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    GeneratedShaderRd shaderRd(device, ComputeCode());
    EXPECT_EQ(shaderRd.GetName(), "TestComputeShaderRD");
    shaderRd.Initialize(std::vector<std::string>{std::string(), kVariantB});
    EXPECT_EQ(shaderRd.GetVariantCount(), 2);
    EXPECT_EQ(shaderRd.GetGroupCount(), 1);

    const Runic::Core::Rid version = shaderRd.VersionCreate();
    ASSERT_TRUE(version.IsValid());
    shaderRd.VersionSetComputeCode(version, CodeSections{{"compute", "    value += 10u;\n"}}, {}, {}, {});
    EXPECT_TRUE(shaderRd.VersionIsValid(version));
    const ShaderId first = shaderRd.VersionGetShader(version, 0);
    const ShaderId second = shaderRd.VersionGetShader(version, 1);
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    EXPECT_NE(first, second);
    EXPECT_EQ(RunAndRead(device, first), 11u);
    EXPECT_EQ(RunAndRead(device, second), 12u);

    // New code makes new shaders for the same version.
    shaderRd.VersionSetComputeCode(version, CodeSections{{"compute", "    value += 20u;\n"}}, {}, {}, {});
    EXPECT_EQ(RunAndRead(device, shaderRd.VersionGetShader(version, 0)), 21u);

    EXPECT_TRUE(shaderRd.VersionFree(version));
    EXPECT_FALSE(shaderRd.VersionFree(version));
    ExpectValidationClean(device);
}

TEST(ShaderRd, AGroupCompilesWhenEnabledIntoItsPlaceholders) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    GeneratedShaderRd shaderRd(device, ComputeCode());
    constexpr bool kDefaultEnabled = true;
    shaderRd.Initialize(
        std::vector<ShaderRd::VariantDefine>{{0, std::string(), kDefaultEnabled}, {1, kVariantB, !kDefaultEnabled}});
    EXPECT_EQ(shaderRd.GetGroupCount(), 2);
    EXPECT_TRUE(shaderRd.IsGroupEnabled(0));
    EXPECT_FALSE(shaderRd.IsGroupEnabled(1));
    EXPECT_EQ(shaderRd.GetVariantToGroup(1), 1);
    EXPECT_EQ(shaderRd.GetGroupToVariants(1), std::vector<int>{1});

    const Runic::Core::Rid version = shaderRd.VersionCreate();
    shaderRd.VersionSetComputeCode(version, CodeSections{}, {}, {}, {});
    // Until a group's compile has ended the version is not valid, and no variant has a shader (Godot's
    // version_get_shader): the enabled group's first.
    EXPECT_EQ(RunAndRead(device, shaderRd.VersionGetShader(version, 0)), 1u);
    const ShaderId placeholder = shaderRd.VersionGetShader(version, 1);
    ASSERT_TRUE(placeholder); // a placeholder: its id now, its shader when the group compiles

    shaderRd.EnableGroup(1);
    EXPECT_TRUE(shaderRd.IsGroupEnabled(1));
    const ShaderId compiled = shaderRd.VersionGetShader(version, 1);
    EXPECT_EQ(compiled, placeholder);
    EXPECT_EQ(RunAndRead(device, compiled), 2u);

    EXPECT_TRUE(shaderRd.VersionFree(version));
    ExpectValidationClean(device);
}

TEST(ShaderRd, ADisabledVariantHasNoShader) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    GeneratedShaderRd shaderRd(device, ComputeCode());
    shaderRd.Initialize(std::vector<std::string>{std::string(), kVariantB});
    shaderRd.SetVariantEnabled(1, false);
    EXPECT_FALSE(shaderRd.IsVariantEnabled(1));

    const Runic::Core::Rid version = shaderRd.VersionCreate();
    shaderRd.VersionSetComputeCode(version, CodeSections{}, {}, {}, {});
    EXPECT_TRUE(shaderRd.VersionGetShader(version, 0));
    EXPECT_FALSE(shaderRd.VersionGetShader(version, 1));

    // Once a version exists, the variants stay as they are.
    shaderRd.SetVariantEnabled(1, true);
    EXPECT_FALSE(shaderRd.IsVariantEnabled(1));

    EXPECT_TRUE(shaderRd.VersionFree(version));
}

TEST(ShaderRd, CodeThatDoesNotCompileLeavesTheVersionInvalid) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    GeneratedShaderRd shaderRd(device, ComputeCode());
    shaderRd.Initialize(std::vector<std::string>{std::string(), kVariantB});
    const Runic::Core::Rid version = shaderRd.VersionCreate();
    shaderRd.VersionSetComputeCode(version, CodeSections{{"compute", "    value += missing_value;\n"}}, {}, {}, {});
    EXPECT_FALSE(shaderRd.VersionIsValid(version));
    EXPECT_FALSE(shaderRd.VersionGetShader(version, 0));

    // Code that compiles makes it valid again.
    shaderRd.VersionSetComputeCode(version, CodeSections{}, {}, {}, {});
    EXPECT_TRUE(shaderRd.VersionIsValid(version));
    EXPECT_TRUE(shaderRd.VersionFree(version));
}

TEST(ShaderRd, TheNativeSourceCodeHasEveryVariant) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    GeneratedShaderRd shaderRd(device, ComputeCode());
    shaderRd.Initialize(std::vector<std::string>{std::string(), kVariantB}, "\n#define ENGINE_TEST_GENERAL\n");
    const Runic::Core::Rid version = shaderRd.VersionCreate();
    shaderRd.VersionSetComputeCode(version, CodeSections{{"compute", "    value += 3u;\n"}}, {},
                                   "uint engine_test_global;\n", {"#define ENGINE_TEST_CUSTOM\n"});
    const ShaderNativeSourceCode source = shaderRd.VersionGetNativeSourceCode(version);
    ASSERT_EQ(source.versions.size(), 2u);
    for (std::size_t i = 0; i < source.versions.size(); i++) {
        ASSERT_EQ(source.versions[i].stages.size(), 1u);
        EXPECT_EQ(source.versions[i].stages[0].name, "compute");
        const std::string &code = source.versions[i].stages[0].code;
        EXPECT_NE(code.find("#define ENGINE_TEST_GENERAL"), std::string::npos);
        EXPECT_NE(code.find("#define ENGINE_TEST_CUSTOM"), std::string::npos);
        EXPECT_NE(code.find("uint engine_test_global;"), std::string::npos);
        EXPECT_NE(code.find("value += 3u;"), std::string::npos);
        EXPECT_EQ(code.find("#define ENGINE_TEST_VARIANT_B") != std::string::npos, i == 1);
    }
    const std::vector<std::string> stages = shaderRd.VersionBuildVariantStageSources(version, 1);
    ASSERT_EQ(stages.size(), kShaderStageCount);
    EXPECT_EQ(stages[static_cast<std::size_t>(ShaderStage::Compute)], source.versions[1].stages[0].code);
    EXPECT_TRUE(shaderRd.VersionFree(version));
}

TEST(ShaderRd, AVersionIsSavedToTheCacheAndLoadedFromIt) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "runic_test_shader_cache";
    ScopedShaderCache cache(dir);
    const CodeSections code{{"compute", "    value += 40u;\n"}};

    std::filesystem::path file;
    {
        GeneratedShaderRd shaderRd(device, ComputeCode());
        shaderRd.Initialize(std::vector<std::string>{std::string(), kVariantB});
        const Runic::Core::Rid version = shaderRd.VersionCreate();
        shaderRd.VersionSetComputeCode(version, code, {}, {}, {});
        ASSERT_TRUE(shaderRd.VersionIsValid(version));

        // <name>/<group's SHA-256>/<version's SHA-1>.<api>.cache, in the user folder.
        const std::string relative = shaderRd.VersionGetCacheFileRelativePath(version, 0, "vulkan");
        EXPECT_EQ(relative.rfind("TestComputeShaderRD/", 0), 0u) << relative;
        EXPECT_TRUE(relative.ends_with(".vulkan.cache")) << relative;
        file = dir / relative;
        ASSERT_TRUE(std::filesystem::exists(file));
        const std::vector<std::uint8_t> bytes = ReadBytes(file);
        ASSERT_GE(bytes.size(), 12u);
        EXPECT_EQ(std::string(reinterpret_cast<const char *>(bytes.data()), 4), "GDSC");
        EXPECT_EQ(WordAt(bytes, 4), 4u);
        EXPECT_EQ(WordAt(bytes, 8), 2u);
        EXPECT_TRUE(shaderRd.VersionFree(version));
    }

    // The same template and code again: the shaders come from the file, which is not written again.
    const std::filesystem::file_time_type written = std::filesystem::last_write_time(file);
    GeneratedShaderRd shaderRd(device, ComputeCode());
    shaderRd.Initialize(std::vector<std::string>{std::string(), kVariantB});
    const Runic::Core::Rid version = shaderRd.VersionCreate();
    shaderRd.VersionSetComputeCode(version, code, {}, {}, {});
    ASSERT_TRUE(shaderRd.VersionIsValid(version));
    EXPECT_EQ(std::filesystem::last_write_time(file), written);
    EXPECT_EQ(RunAndRead(device, shaderRd.VersionGetShader(version, 0)), 41u);
    EXPECT_EQ(RunAndRead(device, shaderRd.VersionGetShader(version, 1)), 42u);

    // Other code is another file.
    const Runic::Core::Rid other = shaderRd.VersionCreate();
    shaderRd.VersionSetComputeCode(other, CodeSections{{"compute", "    value += 50u;\n"}}, {}, {}, {});
    EXPECT_NE(shaderRd.VersionGetCacheFileRelativePath(other, 0, "vulkan"),
              shaderRd.VersionGetCacheFileRelativePath(version, 0, "vulkan"));
    EXPECT_TRUE(shaderRd.VersionFree(other));
    EXPECT_TRUE(shaderRd.VersionFree(version));
    ExpectValidationClean(device);
}

TEST(ShaderRd, TheVariantsCompileOnTheDevicesWorkerPool) {
    // Godot compiles a group's variants as a WorkerThreadPool group task; Runic's is the device's pool.
    Runic::Core::WorkerPoolSpec poolSpec;
    poolSpec.workers = 4;
    Runic::Core::WorkerPool pool(poolSpec);
    RenderDeviceSpec spec = TestDeviceSpec();
    spec.workerPool = &pool;
    auto created = RenderDevice::Create(spec);
    TestDevice test{created ? std::move(created).Value() : nullptr,
                    created ? std::string() : created.GetError().message};
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    constexpr int kVariants = 8;
    std::vector<std::string> variants;
    for (int i = 0; i < kVariants; i++) {
        variants.push_back(std::format("\n#define ENGINE_TEST_ADD {}u\n", i));
    }
    GeneratedShaderRd shaderRd(device, ComputeCode());
    shaderRd.Initialize(variants);
    const Runic::Core::Rid version = shaderRd.VersionCreate();
    shaderRd.VersionSetComputeCode(version, CodeSections{{"compute", "    value += ENGINE_TEST_ADD;\n"}}, {}, {}, {});
    ASSERT_TRUE(shaderRd.VersionIsValid(version));
    for (int i = 0; i < kVariants; i++) {
        EXPECT_EQ(RunAndRead(device, shaderRd.VersionGetShader(version, i)), 1u + static_cast<std::uint32_t>(i));
    }
    EXPECT_TRUE(shaderRd.VersionFree(version));
    ExpectValidationClean(device);
}
