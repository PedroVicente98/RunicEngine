// REN-1: the render device on a real Vulkan GPU (or lavapipe on CI): a triangle drawn into a texture
// and read back, compute dispatches that depend on each other, frames in flight, labels and names,
// and freed handles. Every test checks the validation layer reported nothing.

#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "TestShaders.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

constexpr Extent kTargetSize{64, 64};
constexpr std::uint32_t kValueCount = 256;
constexpr std::uint32_t kGroupSize = 64;

struct Rgba8 {
    std::uint8_t r, g, b, a;
    friend bool operator==(Rgba8, Rgba8) = default;
};

Rgba8 PixelAt(const std::vector<std::byte> &pixels, Extent size, std::uint32_t x, std::uint32_t y) {
    Rgba8 pixel{};
    std::memcpy(&pixel, pixels.data() + (static_cast<std::size_t>(y) * size.width + x) * sizeof(Rgba8),
                sizeof(Rgba8));
    return pixel;
}

std::vector<std::uint32_t> ToWords(const std::vector<std::byte> &bytes) {
    std::vector<std::uint32_t> words(bytes.size() / sizeof(std::uint32_t));
    std::memcpy(words.data(), bytes.data(), words.size() * sizeof(std::uint32_t));
    return words;
}

// The triangle's shader: one vertex buffer of vec2, a uniform buffer with the color at set 0.
ShaderId CreateTriangleShader(RenderDevice &device) {
    ShaderSpec spec;
    spec.stages = {{ShaderStage::Vertex, kTriangleVertex}, {ShaderStage::Fragment, kTriangleFragment}};
    spec.uniformSets = {{{0, UniformType::UniformBuffer, ShaderStages::Fragment}}};
    spec.name = "engine:test_triangle";
    return device.CreateShader(spec);
}

struct ScaleParams {
    std::uint32_t factor;
    std::uint32_t offset;
};

ShaderId CreateScaleShader(RenderDevice &device) {
    ShaderSpec spec;
    spec.stages = {{ShaderStage::Compute, kScaleCompute}};
    spec.uniformSets = {{{0, UniformType::StorageBuffer, ShaderStages::Compute, false},
                         {1, UniformType::StorageBuffer, ShaderStages::Compute, true}}};
    spec.pushConstantBytes = sizeof(ScaleParams);
    spec.name = "engine:test_scale";
    return device.CreateShader(spec);
}

void Dispatch(RenderDevice &device, ComputePipelineId pipeline, UniformSetId set, ScaleParams params) {
    const ComputeListId list = device.ComputeListBegin();
    device.ComputeListBindComputePipeline(list, pipeline);
    device.ComputeListBindUniformSet(list, set, 0);
    device.ComputeListSetPushConstant(list, Bytes(params));
    device.ComputeListDispatch(list, kValueCount / kGroupSize, 1, 1);
    device.ComputeListEnd();
}

} // namespace

TEST(RenderDeviceTypes, FormatsKnowTheirSize) {
    EXPECT_EQ(FormatBytes(DataFormat::R8G8B8A8Unorm), 4u);
    EXPECT_EQ(FormatBytes(DataFormat::R32G32Sfloat), 8u);
    EXPECT_EQ(FormatBytes(DataFormat::R32G32B32A32Sfloat), 16u);
    EXPECT_EQ(FormatBytes(DataFormat::Undefined), 0u);
    EXPECT_TRUE(IsDepthFormat(DataFormat::D32Sfloat));
    EXPECT_FALSE(IsDepthFormat(DataFormat::B8G8R8A8Unorm));
    EXPECT_FALSE(BufferId{});
    EXPECT_TRUE(HasAll(BufferUsage::Storage | BufferUsage::CopyFrom, BufferUsage::Storage));
}

TEST(RenderDevice, OpensAGpu) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    const DeviceInfo &info = test.device->Info();
    EXPECT_FALSE(info.name.empty());
    EXPECT_FALSE(info.apiVersion.empty());
    EXPECT_EQ(test.device->FramesDrawn(), 0u);
    ExpectValidationClean(*test.device);
}

TEST(RenderDevice, DrawsATriangleIntoATexture) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    const TextureId target = device.CreateTexture(
        {DataFormat::R8G8B8A8Unorm, kTargetSize,
         TextureUsage::ColorAttachment | TextureUsage::CanCopyFrom, "engine:test_target"});
    const FramebufferId framebuffer = device.CreateFramebuffer({{target}, "engine:test_framebuffer"});
    ASSERT_TRUE(target);
    ASSERT_TRUE(framebuffer);

    const std::array<float, 6> vertices{-0.5f, 0.5f, 0.5f, 0.5f, 0.0f, -0.5f};
    const BufferId vertexBuffer = device.CreateBuffer(
        {sizeof(vertices), BufferUsage::Vertex, "engine:test_vertices", std::as_bytes(std::span(vertices))});
    const Runic::Math::Vec4 green{0.0f, 1.0f, 0.0f, 1.0f};
    const BufferId tint = device.CreateBuffer({sizeof(green), BufferUsage::Uniform, "engine:test_tint", Bytes(green)});

    const ShaderId shader = CreateTriangleShader(device);
    ASSERT_TRUE(shader);
    RenderPipelineSpec pipelineSpec;
    pipelineSpec.shader = shader;
    pipelineSpec.framebufferFormat = device.GetFramebufferFormat(framebuffer);
    pipelineSpec.vertexLayout = {2 * sizeof(float), {{0, DataFormat::R32G32Sfloat, 0}}};
    pipelineSpec.name = "engine:test_triangle";
    const RenderPipelineId pipeline = device.CreateRenderPipeline(pipelineSpec);
    ASSERT_TRUE(pipeline);
    const Uniform tintUniform{0, UniformType::UniformBuffer, tint, {}};
    const UniformSetId set = device.CreateUniformSet({&tintUniform, 1}, shader, 0);
    ASSERT_TRUE(set);

    const ClearColor blue{0.0f, 0.0f, 1.0f, 1.0f};
    device.BeginLabel("engine:test_triangle_pass", {1.0f, 1.0f, 0.0f, 1.0f});
    const DrawListId list = device.DrawListBegin(framebuffer, AttachmentLoad::Clear, {&blue, 1});
    ASSERT_TRUE(list);
    device.DrawListBindRenderPipeline(list, pipeline);
    device.DrawListBindUniformSet(list, set, 0);
    device.DrawListBindVertexBuffer(list, vertexBuffer);
    device.DrawListDraw(list, 3);
    device.DrawListEnd();
    device.EndLabel();

    const std::vector<std::byte> pixels = device.GetTextureData(target);
    ASSERT_EQ(pixels.size(), std::size_t{kTargetSize.width} * kTargetSize.height * sizeof(Rgba8));
    EXPECT_EQ(PixelAt(pixels, kTargetSize, 32, 32), (Rgba8{0, 255, 0, 255})); // inside
    EXPECT_EQ(PixelAt(pixels, kTargetSize, 1, 1), (Rgba8{0, 0, 255, 255}));   // cleared
    EXPECT_EQ(PixelAt(pixels, kTargetSize, 62, 1), (Rgba8{0, 0, 255, 255}));

    device.Free(set);
    device.Free(pipeline);
    device.Free(shader);
    device.Free(framebuffer);
    device.Free(target);
    device.Free(vertexBuffer);
    device.Free(tint);
    device.Flush();
    ExpectValidationClean(device);
}

TEST(RenderDevice, RunsComputeDispatchesThatDependOnEachOther) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    std::vector<std::uint32_t> input(kValueCount);
    for (std::uint32_t i = 0; i < kValueCount; ++i) {
        input[i] = i;
    }
    const std::uint64_t bytes = kValueCount * sizeof(std::uint32_t);
    const BufferUsage usage = BufferUsage::Storage | BufferUsage::CopyFrom;
    const BufferId source = device.CreateBuffer({bytes, usage, "engine:test_source", std::as_bytes(std::span(input))});
    const BufferId middle = device.CreateBuffer({bytes, usage, "engine:test_middle", {}});
    const BufferId result = device.CreateBuffer({bytes, usage, "engine:test_result", {}});

    const ShaderId shader = CreateScaleShader(device);
    ASSERT_TRUE(shader);
    const ComputePipelineId pipeline = device.CreateComputePipeline({shader, "engine:test_scale"});
    ASSERT_TRUE(pipeline);
    const std::array<Uniform, 2> first{Uniform{0, UniformType::StorageBuffer, source, {}},
                                       Uniform{1, UniformType::StorageBuffer, middle, {}}};
    const std::array<Uniform, 2> second{Uniform{0, UniformType::StorageBuffer, middle, {}},
                                        Uniform{1, UniformType::StorageBuffer, result, {}}};
    const UniformSetId firstSet = device.CreateUniformSet(first, shader, 0);
    const UniformSetId secondSet = device.CreateUniformSet(second, shader, 0);

    Dispatch(device, pipeline, firstSet, {3, 7});  // middle = 3i + 7
    Dispatch(device, pipeline, secondSet, {2, 1}); // result = 2 middle + 1

    const std::vector<std::uint32_t> values = ToWords(device.GetBufferData(result));
    ASSERT_EQ(values.size(), kValueCount);
    for (std::uint32_t i = 0; i < kValueCount; ++i) {
        ASSERT_EQ(values[i], 2 * (3 * i + 7) + 1) << "at " << i;
    }
    ExpectValidationClean(device);
}

TEST(RenderDevice, AnUpdateReachesTheNextDispatch) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    const std::uint64_t bytes = kValueCount * sizeof(std::uint32_t);
    const BufferUsage usage = BufferUsage::Storage | BufferUsage::CopyFrom;
    const BufferId source = device.CreateBuffer({bytes, usage, "engine:test_source", {}});
    const BufferId result = device.CreateBuffer({bytes, usage, "engine:test_result", {}});
    const ShaderId shader = CreateScaleShader(device);
    const ComputePipelineId pipeline = device.CreateComputePipeline({shader, "engine:test_scale"});
    const std::array<Uniform, 2> uniforms{Uniform{0, UniformType::StorageBuffer, source, {}},
                                          Uniform{1, UniformType::StorageBuffer, result, {}}};
    const UniformSetId set = device.CreateUniformSet(uniforms, shader, 0);

    for (std::uint32_t frame = 0; frame < 4; ++frame) {
        const std::vector<std::uint32_t> input(kValueCount, frame);
        ASSERT_TRUE(device.UpdateBuffer(source, 0, std::as_bytes(std::span(input))));
        Dispatch(device, pipeline, set, {1, 100});
        device.SwapBuffers();
    }
    EXPECT_EQ(device.FramesDrawn(), 4u);
    const std::vector<std::uint32_t> values = ToWords(device.GetBufferData(result));
    ASSERT_EQ(values.size(), kValueCount);
    EXPECT_EQ(values.front(), 103u);
    EXPECT_EQ(values.back(), 103u);
    ExpectValidationClean(device);
}

TEST(RenderDevice, RejectsWhatItCannotBuild) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    EXPECT_FALSE(device.CreateBuffer({0, BufferUsage::Storage, "engine:test_empty", {}}));
    EXPECT_FALSE(device.CreateTexture({DataFormat::R8G8B8A8Unorm, {0, 0}, TextureUsage::Sampling, "engine:test_empty"}));
    EXPECT_FALSE(device.CreateShader({}));

    const BufferId buffer = device.CreateBuffer({16, BufferUsage::Storage | BufferUsage::CopyFrom, "engine:test_buffer", {}});
    ASSERT_TRUE(buffer);
    device.Free(buffer);
    EXPECT_TRUE(device.GetBufferData(buffer).empty()); // a freed handle names nothing
    const std::array<std::byte, 4> data{};
    EXPECT_FALSE(device.UpdateBuffer(buffer, 0, data));
    ExpectValidationClean(device);
}
