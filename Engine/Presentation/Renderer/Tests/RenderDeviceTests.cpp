// REN-1: the render device on a real Vulkan GPU (or lavapipe on CI): a triangle drawn into a
// texture and read back, compute dispatches that depend on each other, frames in flight, labels and
// names, and freed handles. Every test checks the validation layer reported nothing. REN-6 (step 3): on Godot 4.8's
// RenderingDevice calls; a device without a window is one of Godot's local devices, whose reads flush and wait.

#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "RendererTestComputeShaders.hpp"
#include "RendererTestShaders.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

constexpr std::uint32_t kTargetSize = 64;
constexpr std::uint32_t kValueCount = 256;
constexpr std::uint32_t kGroupSize = 64;
constexpr std::uint32_t kValueBytes = kValueCount * sizeof(std::uint32_t);

struct Rgba8 {
    std::uint8_t r, g, b, a;
    friend bool operator==(Rgba8, Rgba8) = default;
};

Rgba8 PixelAt(const std::vector<std::byte> &pixels, std::uint32_t x, std::uint32_t y) {
    Rgba8 pixel{};
    std::memcpy(&pixel, pixels.data() + (static_cast<std::size_t>(y) * kTargetSize + x) * sizeof(Rgba8), sizeof(Rgba8));
    return pixel;
}

std::vector<std::uint32_t> ToWords(const std::vector<std::byte> &bytes) {
    std::vector<std::uint32_t> words(bytes.size() / sizeof(std::uint32_t));
    std::memcpy(words.data(), bytes.data(), words.size() * sizeof(std::uint32_t));
    return words;
}

ShaderId CreateShader(RenderDevice &device, const BakedShader &baked) {
    const std::optional<BakedShaderSource> source = baked.Source();
    if (!source) {
        return {};
    }
    return device.ShaderCreateFromSpirv(source->stages, source->name);
}

Uniform BufferUniform(std::uint32_t binding, UniformType type, BufferId buffer) {
    Uniform uniform;
    uniform.binding = binding;
    uniform.uniformType = type;
    uniform.AppendId(buffer);
    return uniform;
}

struct ScaleParams {
    std::uint32_t factor;
    std::uint32_t offset;
};

void Dispatch(RenderDevice &device, ComputePipelineId pipeline, UniformSetId set, ScaleParams params) {
    const ComputeListId list = device.ComputeListBegin();
    device.ComputeListBindComputePipeline(list, pipeline);
    device.ComputeListBindUniformSet(list, set, 0);
    device.ComputeListSetPushConstant(list, &params, sizeof(params));
    device.ComputeListDispatch(list, kValueCount / kGroupSize, 1, 1);
    device.ComputeListEnd();
}

// The scale shader's set: binding 0 read, binding 1 written.
UniformSetId ScaleSet(RenderDevice &device, ShaderId shader, BufferId source, BufferId result) {
    const std::array<Uniform, 2> uniforms{BufferUniform(0, UniformType::StorageBuffer, source),
                                          BufferUniform(1, UniformType::StorageBuffer, result)};
    return device.UniformSetCreate(uniforms, shader, 0);
}

} // namespace

TEST(RenderDeviceTypes, HandlesAndFlags) {
    EXPECT_FALSE(BufferId{});
    EXPECT_TRUE(HasAll(TextureUsage::Sampling | TextureUsage::CanCopyFrom, TextureUsage::Sampling));
}

TEST(RenderDevice, OpensAGpu) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    EXPECT_FALSE(test.device->GetDeviceName().empty());
    EXPECT_FALSE(test.device->GetDeviceApiVersion().empty());
    EXPECT_EQ(test.device->GetDeviceApiName(), "Vulkan");
    // Godot starts counting at the number of frames in flight and counts each frame it begins.
    EXPECT_GT(test.device->GetFramesDrawn(), 0u);
    ExpectValidationClean(*test.device);
}

TEST(RenderDevice, DrawsATriangleIntoATexture) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    TextureFormat format;
    format.format = DataFormat::R8G8B8A8Unorm;
    format.width = kTargetSize;
    format.height = kTargetSize;
    format.usageBits = TextureUsageBits(TextureUsage::ColorAttachment | TextureUsage::CanCopyFrom);
    TextureId target = device.TextureCreate(format, TextureView());
    ASSERT_TRUE(target);
    device.SetResourceName(target, "engine:test_target");
    FramebufferId framebuffer = device.FramebufferCreate({target});
    ASSERT_TRUE(framebuffer);

    const std::array<float, 6> vertices{-0.5f, 0.5f, 0.5f, 0.5f, 0.0f, -0.5f};
    BufferId vertexBuffer = device.VertexBufferCreate(sizeof(vertices), BytesOf(vertices));
    ASSERT_TRUE(vertexBuffer);
    device.SetResourceName(vertexBuffer, "engine:test_vertices");
    VertexAttribute position;
    position.location = 0;
    position.format = DataFormat::R32G32Sfloat;
    position.stride = 2 * sizeof(float);
    const VertexFormatId vertexFormat = device.VertexFormatCreate({position});
    ASSERT_NE(vertexFormat, kInvalidFormatId);
    VertexArrayId vertexArray = device.VertexArrayCreate(3, vertexFormat, {vertexBuffer});
    ASSERT_TRUE(vertexArray);
    const Runic::Math::Vec4 green{0.0f, 1.0f, 0.0f, 1.0f};
    BufferId tint = device.UniformBufferCreate(sizeof(green), Bytes(green));
    ASSERT_TRUE(tint);

    ShaderId shader = CreateShader(device, kTriangle);
    ASSERT_TRUE(shader);
    RenderPipelineId pipeline = device.RenderPipelineCreate(
        shader, device.FramebufferGetFormat(framebuffer), vertexFormat, PrimitiveTopology::Triangles,
        PipelineRasterizationState(), PipelineMultisampleState(), PipelineDepthStencilState(),
        PipelineColorBlendState::CreateDisabled());
    ASSERT_TRUE(pipeline);
    device.SetResourceName(pipeline, "engine:test_triangle");
    const Uniform tintUniform = BufferUniform(0, UniformType::UniformBuffer, tint);
    UniformSetId set = device.UniformSetCreate(SpanOfOne(tintUniform), shader, 0);
    ASSERT_TRUE(set);

    const ClearColor blue{0.0f, 0.0f, 1.0f, 1.0f};
    device.DrawCommandBeginLabel("engine:test_triangle_pass", {1.0f, 1.0f, 0.0f, 1.0f});
    const DrawListId list = device.DrawListBegin(framebuffer, DrawFlags::ClearColorAll, SpanOfOne(blue));
    ASSERT_NE(list, kInvalidId);
    device.DrawListBindRenderPipeline(list, pipeline);
    device.DrawListBindUniformSet(list, set, 0);
    device.DrawListBindVertexArray(list, vertexArray);
    device.DrawListDraw(list, kNoIndices);
    device.DrawListEnd();
    device.DrawCommandEndLabel();

    const std::vector<std::byte> pixels = TextureBytes(device, target);
    ASSERT_EQ(pixels.size(), std::size_t{kTargetSize} * kTargetSize * sizeof(Rgba8));
    EXPECT_EQ(PixelAt(pixels, 32, 32), (Rgba8{0, 255, 0, 255})); // inside
    EXPECT_EQ(PixelAt(pixels, 1, 1), (Rgba8{0, 0, 255, 255}));   // cleared
    EXPECT_EQ(PixelAt(pixels, 62, 1), (Rgba8{0, 0, 255, 255}));

    // Dependents before what they use (freeing the root would free them too).
    FreeRidIfValid(device, set);
    FreeRidIfValid(device, pipeline);
    FreeRidIfValid(device, shader);
    FreeRidIfValid(device, framebuffer);
    FreeRidIfValid(device, target);
    device.FreeRid(vertexArray);
    device.FreeRid(vertexBuffer);
    device.FreeRid(tint);
    SubmitAndSync(device);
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
    const BufferId source = device.StorageBufferCreate(kValueBytes, BytesOf(input));
    const BufferId middle = device.StorageBufferCreate(kValueBytes);
    const BufferId result = device.StorageBufferCreate(kValueBytes);
    ASSERT_TRUE(source && middle && result);
    device.SetResourceName(result, "engine:test_result");

    const ShaderId shader = CreateShader(device, kScale);
    ASSERT_TRUE(shader);
    const ComputePipelineId pipeline = device.ComputePipelineCreate(shader);
    ASSERT_TRUE(pipeline);
    const UniformSetId firstSet = ScaleSet(device, shader, source, middle);
    const UniformSetId secondSet = ScaleSet(device, shader, middle, result);
    ASSERT_TRUE(firstSet && secondSet);

    Dispatch(device, pipeline, firstSet, {3, 7});  // middle = 3i + 7
    Dispatch(device, pipeline, secondSet, {2, 1}); // result = 2 middle + 1

    const std::vector<std::uint32_t> values = ToWords(BufferBytes(device, result));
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

    const BufferId source = device.StorageBufferCreate(kValueBytes);
    const BufferId result = device.StorageBufferCreate(kValueBytes);
    const ShaderId shader = CreateShader(device, kScale);
    ASSERT_TRUE(shader);
    const ComputePipelineId pipeline = device.ComputePipelineCreate(shader);
    const UniformSetId set = ScaleSet(device, shader, source, result);
    ASSERT_TRUE(set);

    const std::uint64_t framesBefore = device.GetFramesDrawn();
    for (std::uint32_t frame = 0; frame < 4; ++frame) {
        const std::vector<std::uint32_t> input(kValueCount, frame);
        ASSERT_TRUE(device.BufferUpdate(source, 0, kValueBytes, input.data()));
        Dispatch(device, pipeline, set, {1, 100});
        device.SwapBuffers(kPresentScreens); // no screen: the frame is submitted, the next one begins
    }
    EXPECT_EQ(device.GetFramesDrawn() - framesBefore, 4u);
    const std::vector<std::uint32_t> values = ToWords(BufferBytes(device, result));
    ASSERT_EQ(values.size(), kValueCount);
    EXPECT_EQ(values.front(), 103u);
    EXPECT_EQ(values.back(), 103u);
    ExpectValidationClean(device);
}

TEST(RenderDevice, RejectsWhatItCannotBuild) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    TextureFormat empty;
    empty.format = DataFormat::R8G8B8A8Unorm;
    empty.width = 0;
    empty.height = 0;
    empty.usageBits = TextureUsageBits(TextureUsage::Sampling);
    EXPECT_FALSE(device.TextureCreate(empty, TextureView())); // Godot: width and height of at least 1
    const std::vector<std::uint8_t> notAShader{1, 2, 3, 4};
    EXPECT_FALSE(device.ShaderCreateFromBytecode(notAShader));
    const std::array<std::uint8_t, 4> tooShort{};
    EXPECT_FALSE(device.StorageBufferCreate(16, tooShort)); // the data must be the whole buffer

    const BufferId buffer = device.StorageBufferCreate(16);
    ASSERT_TRUE(buffer);
    device.FreeRid(buffer);
    EXPECT_TRUE(device.BufferGetData(buffer).empty()); // a freed handle names nothing
    const std::array<std::byte, 4> data{};
    EXPECT_FALSE(device.BufferUpdate(buffer, 0, sizeof(data), data.data()));
    ExpectValidationClean(device);
}
