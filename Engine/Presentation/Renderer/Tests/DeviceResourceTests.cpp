// REN-3's device additions, Godot's RenderingDevice features the scene renderer needs: texture
// views (an sRGB view of RGBA8 memory), array textures and their slices, samplers apart from their
// textures, descriptor arrays, index buffers, several vertex buffers, a depth attachment, depth
// testing, and specialization constants. REN-6 (step 3): on Godot 4.8's RenderingDevice calls.

#include "Drivers/Vulkan/VulkanShaderContainer.hpp"
#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "RendererTestFillShaders.hpp"
#include "RendererTestQuadShaders.hpp"
#include "RendererTestShaders.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <memory>
#include <optional>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

constexpr std::uint32_t kTarget = 4;
constexpr std::size_t kRgba = 4;

std::array<std::uint8_t, kRgba> PixelAt(const std::vector<std::byte> &pixels, std::uint32_t x, std::uint32_t y,
                                        std::uint32_t width) {
    std::array<std::uint8_t, kRgba> pixel{};
    std::memcpy(pixel.data(), pixels.data() + (static_cast<std::size_t>(y) * width + x) * kRgba, kRgba);
    return pixel;
}

ShaderId CreateShader(RenderDevice &device, const BakedShader &baked) {
    const std::optional<BakedShaderSource> source = baked.Source();
    if (!source) {
        return {};
    }
    return device.ShaderCreateFromSpirv(source->stages, source->name);
}

// The layout Godot's reflection reads from a baked shader (the device's shader container).
ShaderReflection Reflect(const BakedShader &baked) {
    const std::optional<BakedShaderSource> source = baked.Source();
    EXPECT_TRUE(source.has_value());
    Detail::VulkanShaderContainerFormat format;
    std::unique_ptr<Detail::ShaderContainer> container = format.CreateContainer();
    EXPECT_TRUE(container->SetCodeFromSpirv(source->name, source->stages));
    return container->GetShaderReflection();
}

TextureFormat ColorFormat(std::uint32_t width, std::uint32_t height, TextureUsage usage) {
    TextureFormat format;
    format.format = DataFormat::R8G8B8A8Unorm;
    format.width = width;
    format.height = height;
    format.usageBits = TextureUsageBits(usage);
    return format;
}

// A 1 x 1 RGBA8 texture of one color, which an sRGB view may share.
TextureId SolidTexture(RenderDevice &device, std::array<std::uint8_t, kRgba> color) {
    TextureFormat format = ColorFormat(1, 1, TextureUsage::Sampling | TextureUsage::CanCopyFrom);
    format.shareableFormats = {DataFormat::R8G8B8A8Unorm, DataFormat::R8G8B8A8Srgb};
    const TextureId texture =
        device.TextureCreate(format, TextureView(), {std::vector<std::uint8_t>(color.begin(), color.end())});
    device.SetResourceName(texture, "engine:test_solid");
    return texture;
}

Uniform IdsUniform(std::uint32_t binding, UniformType type, std::initializer_list<Core::Rid> ids) {
    Uniform uniform;
    uniform.binding = binding;
    uniform.uniformType = type;
    for (const Core::Rid id : ids) {
        uniform.AppendId(id);
    }
    return uniform;
}

} // namespace

TEST(DeviceResources, AnSrgbViewDecodesTheSameMemory) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    const TextureId texture = SolidTexture(device, {188, 0, 0, 255});
    ASSERT_TRUE(texture);
    TextureView srgb;
    srgb.format = DataFormat::R8G8B8A8Srgb;
    EXPECT_TRUE(device.TextureCreateShared(srgb, texture));
    TextureView foreign;
    foreign.format = DataFormat::R16G16B16A16Sfloat; // not one of the texture's shareable formats
    EXPECT_FALSE(device.TextureCreateShared(foreign, texture));
    const TextureFormat format = device.TextureGetFormat(texture);
    EXPECT_EQ(format.width, 1u);
    EXPECT_EQ(format.height, 1u);
    ExpectValidationClean(device);
}

TEST(DeviceResources, AnArrayTextureKeepsEachLayer) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    const std::vector<std::uint8_t> first{1, 2, 3, 4}, second{5, 6, 7, 8};
    TextureFormat format =
        ColorFormat(1, 1, TextureUsage::Sampling | TextureUsage::CanCopyFrom | TextureUsage::CanUpdate);
    format.textureType = TextureType::Texture2DArray;
    format.arrayLayers = 2;
    const TextureId texture = device.TextureCreate(format, TextureView(), {first, second});
    ASSERT_TRUE(texture);
    device.SetResourceName(texture, "engine:test_layers");
    EXPECT_EQ(device.TextureGetData(texture, 1)[0], 5);
    const std::vector<std::uint8_t> replaced{9, 9, 9, 9};
    ASSERT_TRUE(device.TextureUpdate(texture, 0, replaced));
    EXPECT_EQ(device.TextureGetData(texture, 0)[0], 9);
    EXPECT_EQ(device.TextureGetData(texture, 1)[0], 5);
    EXPECT_TRUE(device.TextureCreateSharedFromSlice(TextureView(), texture, 1, 0)); // the second layer, as a 2D view
    ExpectValidationClean(device);
}

TEST(DeviceResources, DrawsAnIndexedTexturedQuadWithDepthAndASpecializationConstant) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    const ShaderReflection layout = Reflect(kTexturedQuad);
    ASSERT_EQ(layout.uniformSets.size(), 1u);
    ASSERT_EQ(layout.uniformSets[0].size(), 3u);
    EXPECT_EQ(layout.uniformSets[0][0].type, UniformType::Texture);
    EXPECT_EQ(layout.uniformSets[0][1].type, UniformType::Sampler);
    EXPECT_EQ(layout.uniformSets[0][2].length, 2u);
    EXPECT_EQ(layout.vertexInputMask, 0b11u); // locations 0 (position) and 1 (uv)
    const ShaderId shader = CreateShader(device, kTexturedQuad);
    ASSERT_TRUE(shader);

    const TextureId color = device.TextureCreate(
        ColorFormat(kTarget, kTarget, TextureUsage::ColorAttachment | TextureUsage::CanCopyFrom), TextureView());
    TextureFormat depthFormat;
    depthFormat.format = DataFormat::D32Sfloat;
    depthFormat.width = kTarget;
    depthFormat.height = kTarget;
    depthFormat.usageBits = TextureUsageBits(TextureUsage::DepthStencilAttachment);
    const TextureId depth = device.TextureCreate(depthFormat, TextureView());
    ASSERT_TRUE(color && depth);
    const FramebufferId framebuffer = device.FramebufferCreate({color, depth});
    ASSERT_TRUE(framebuffer);

    // Positions and uvs in two buffers (bindings 0 and 1), four corners drawn as two indexed triangles.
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

    PipelineDepthStencilState depthState;
    depthState.enableDepthTest = true;
    depthState.enableDepthWrite = true;
    depthState.depthCompareOperator = CompareOp::Less;
    PipelineSpecializationConstant swapRedAndBlue;
    swapRedAndBlue.type = SpecializationConstantType::Bool;
    swapRedAndBlue.constantId = 0;
    swapRedAndBlue.intValue = 1;
    const RenderPipelineId pipeline = device.RenderPipelineCreate(
        shader, device.FramebufferGetFormat(framebuffer), vertexFormat, PrimitiveTopology::Triangles,
        PipelineRasterizationState(), PipelineMultisampleState(), depthState, PipelineColorBlendState::CreateDisabled(),
        PipelineDynamicState::None, kFirstPass, {swapRedAndBlue});
    ASSERT_TRUE(pipeline);
    device.SetResourceName(pipeline, "engine:test_quad");

    const std::array<float, 8> positions{-1, -1, 1, -1, -1, 1, 1, 1};
    const std::array<float, 8> uvs{0, 0, 1, 0, 0, 1, 1, 1};
    const std::array<std::uint16_t, 6> indices{0, 1, 2, 2, 1, 3};
    const BufferId positionBuffer = device.VertexBufferCreate(sizeof(positions), BytesOf(positions));
    const BufferId uvBuffer = device.VertexBufferCreate(sizeof(uvs), BytesOf(uvs));
    const VertexArrayId vertexArray = device.VertexArrayCreate(4, vertexFormat, {positionBuffer, uvBuffer});
    ASSERT_TRUE(vertexArray);
    const BufferId indexBuffer = device.IndexBufferCreate(6, IndexFormat::Uint16, BytesOf(indices));
    const IndexArrayId indexArray = device.IndexArrayCreate(indexBuffer, 0, 6);
    ASSERT_TRUE(indexArray);

    const TextureId red = SolidTexture(device, {200, 0, 0, 255});
    const TextureId black = SolidTexture(device, {0, 0, 0, 255});
    const TextureId green = SolidTexture(device, {0, 40, 0, 255});
    const SamplerId sampler = device.SamplerCreate(SamplerState());
    ASSERT_TRUE(sampler);
    const std::array<Uniform, 3> uniforms{IdsUniform(0, UniformType::Texture, {red}),
                                          IdsUniform(1, UniformType::Sampler, {sampler}),
                                          IdsUniform(2, UniformType::Texture, {black, green})};
    // Made for another shader with the same set layout: it binds to this pipeline (Godot's rule).
    const ShaderId twin = CreateShader(device, kTexturedQuad);
    const UniformSetId set = device.UniformSetCreate(uniforms, twin, 0);
    ASSERT_TRUE(set);

    // The quad at depth 0.5 passes the depth test against the cleared 1.0.
    const ClearColor clear{0.0f, 0.0f, 0.0f, 1.0f};
    const DrawListId list = device.DrawListBegin(framebuffer, DrawFlags::ClearAll, SpanOfOne(clear), 1.0f);
    device.DrawListBindRenderPipeline(list, pipeline);
    device.DrawListBindUniformSet(list, set, 0);
    device.DrawListBindVertexArray(list, vertexArray);
    device.DrawListBindIndexArray(list, indexArray);
    const float nearDepth = 0.5f;
    device.DrawListSetPushConstant(list, &nearDepth, sizeof(nearDepth));
    device.DrawListDraw(list, kUseIndices);
    device.DrawListEnd();

    const std::vector<std::byte> pixels = TextureBytes(device, color);
    const std::array<std::uint8_t, kRgba> pixel = PixelAt(pixels, 2, 2, kTarget);
    EXPECT_EQ(pixel[0], 0);  // red moved to blue by the specialization constant
    EXPECT_EQ(pixel[1], 40); // the array's second texture added
    EXPECT_EQ(pixel[2], 200);
    ExpectValidationClean(device);
}

TEST(DeviceResources, AComputePipelineTakesASpecializationConstant) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    const ShaderId shader = CreateShader(device, kFill);
    ASSERT_TRUE(shader);
    constexpr std::uint32_t kValue = 77;
    constexpr std::uint32_t kCount = 4;
    PipelineSpecializationConstant value;
    value.type = SpecializationConstantType::Int;
    value.constantId = 0;
    value.intValue = kValue;
    const ComputePipelineId pipeline = device.ComputePipelineCreate(shader, {value});
    ASSERT_TRUE(pipeline);
    const BufferId buffer = device.StorageBufferCreate(kCount * sizeof(std::uint32_t));
    device.SetResourceName(buffer, "engine:test_values");
    const Uniform uniform = IdsUniform(0, UniformType::StorageBuffer, {buffer});
    const UniformSetId set = device.UniformSetCreate(SpanOfOne(uniform), shader, 0);
    ASSERT_TRUE(set);
    const ComputeListId list = device.ComputeListBegin();
    device.ComputeListBindComputePipeline(list, pipeline);
    device.ComputeListBindUniformSet(list, set, 0);
    device.ComputeListDispatch(list, kCount, 1, 1);
    device.ComputeListEnd();
    const std::vector<std::byte> data = BufferBytes(device, buffer);
    std::array<std::uint32_t, kCount> values{};
    ASSERT_EQ(data.size(), sizeof(values));
    std::memcpy(values.data(), data.data(), sizeof(values));
    for (const std::uint32_t written : values) {
        EXPECT_EQ(written, kValue);
    }
    ExpectValidationClean(device);
}

TEST(DeviceResources, ASamplerCanCompare) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    SamplerState state;
    state.magFilter = SamplerFilter::Linear;
    state.minFilter = SamplerFilter::Linear;
    state.enableCompare = true;
    state.compareOp = CompareOp::Less;
    const SamplerId sampler = test.device->SamplerCreate(state);
    EXPECT_TRUE(sampler);
    test.device->SetResourceName(sampler, "engine:test_shadow_sampler");
    test.device->FreeRid(sampler);
    ExpectValidationClean(*test.device);
}

namespace {

constexpr std::uint32_t kSmall = 16;

// The test triangle shader (positions at location 0, a tint at set 0) drawn as one triangle that
// covers the whole target, into a fresh RGBA8 target; returns its pixels.
std::vector<std::byte> DrawCoveringTriangle(RenderDevice &device, bool wireframe, std::optional<Math::Rect> scissor) {
    const ShaderId shader = CreateShader(device, kTriangle);
    const TextureId color = device.TextureCreate(
        ColorFormat(kSmall, kSmall, TextureUsage::ColorAttachment | TextureUsage::CanCopyFrom), TextureView());
    const FramebufferId framebuffer = device.FramebufferCreate({color});
    VertexAttribute position;
    position.location = 0;
    position.format = DataFormat::R32G32Sfloat;
    position.stride = 2 * sizeof(float);
    const VertexFormatId vertexFormat = device.VertexFormatCreate({position});
    PipelineRasterizationState rasterization;
    rasterization.wireframe = wireframe;
    const RenderPipelineId pipeline = device.RenderPipelineCreate(
        shader, device.FramebufferGetFormat(framebuffer), vertexFormat, PrimitiveTopology::Triangles, rasterization,
        PipelineMultisampleState(), PipelineDepthStencilState(), PipelineColorBlendState::CreateDisabled());
    EXPECT_TRUE(pipeline);
    const std::array<float, 6> positions{-1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f};
    const BufferId vertices = device.VertexBufferCreate(sizeof(positions), BytesOf(positions));
    const VertexArrayId vertexArray = device.VertexArrayCreate(3, vertexFormat, {vertices});
    const Math::Vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};
    const BufferId tintBuffer = device.UniformBufferCreate(sizeof(tint), Bytes(tint));
    const Uniform uniform = IdsUniform(0, UniformType::UniformBuffer, {tintBuffer});
    const UniformSetId set = device.UniformSetCreate(SpanOfOne(uniform), shader, 0);
    const ClearColor clear{0.0f, 0.0f, 0.0f, 1.0f};
    const DrawListId list = device.DrawListBegin(framebuffer, DrawFlags::ClearColorAll, SpanOfOne(clear));
    if (scissor) {
        device.DrawListEnableScissor(list, *scissor);
    }
    device.DrawListBindRenderPipeline(list, pipeline);
    device.DrawListBindUniformSet(list, set, 0);
    device.DrawListBindVertexArray(list, vertexArray);
    device.DrawListDraw(list, kNoIndices);
    device.DrawListEnd();
    return TextureBytes(device, color);
}

} // namespace

// REN-4 (the overlay's clipped widgets): a scissor keeps drawing inside its rectangle.
TEST(DeviceResources, DrawsOnlyInsideTheScissor) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    const Math::Rect topLeft{{0.0f, 0.0f}, {kSmall / 2.0f, kSmall / 2.0f}};
    const std::vector<std::byte> pixels = DrawCoveringTriangle(*test.device, false, topLeft);
    EXPECT_EQ(PixelAt(pixels, 2, 2, kSmall)[0], 255);
    EXPECT_EQ(PixelAt(pixels, 12, 12, kSmall)[0], 0);
    EXPECT_EQ(PixelAt(pixels, 12, 2, kSmall)[0], 0);
    ExpectValidationClean(*test.device);
}

// REN-4 (the wireframe view mode): a wireframe pipeline draws a triangle's edges, not its inside.
TEST(DeviceResources, AWireframePipelineDrawsEdges) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    const std::vector<std::byte> filled = DrawCoveringTriangle(*test.device, false, std::nullopt);
    EXPECT_EQ(PixelAt(filled, 4, 4, kSmall)[0], 255);
    const std::vector<std::byte> wire = DrawCoveringTriangle(*test.device, true, std::nullopt);
    EXPECT_EQ(PixelAt(wire, 4, 4, kSmall)[0], 0) << "inside the triangle, away from its edges";
    ExpectValidationClean(*test.device);
}

// REN-6 (checkpoint 1, step 5, part 5; a drawable texture's blit): a texture drawn into through its slice, read back,
// drawn into again and read back again. Godot 4.8's second readback waits on the first readback's transfer read
// without naming the copy stage (the parent's access outlives the stages its slice took); the validation layer
// would report it.
TEST(DeviceResources, ASliceDrawnAfterAReadbackKeepsItsBarriersValid) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    const TextureId texture = device.TextureCreate(
        ColorFormat(kTarget, kTarget, TextureUsage::ColorAttachment | TextureUsage::CanCopyFrom), TextureView());
    ASSERT_TRUE(texture);
    device.SetResourceName(texture, "engine:test_drawn_slice");
    const TextureId slice = device.TextureCreateSharedFromSlice(TextureView(), texture, 0, 0);
    ASSERT_TRUE(slice);
    const FramebufferId framebuffer = device.FramebufferCreate({slice});
    ASSERT_TRUE(framebuffer);
    for (const ClearColor clear : {ClearColor{1.0f, 0.0f, 0.0f, 1.0f}, ClearColor{0.0f, 1.0f, 0.0f, 1.0f}}) {
        device.DrawListBegin(framebuffer, DrawFlags::ClearColorAll, SpanOfOne(clear));
        device.DrawListEnd();
        const std::vector<std::uint8_t> pixels = device.TextureGetData(texture, 0);
        ASSERT_EQ(pixels.size(), std::size_t(kTarget) * kTarget * kRgba);
        EXPECT_EQ(pixels[0], clear.r > 0.5f ? 255 : 0);
        EXPECT_EQ(pixels[1], clear.g > 0.5f ? 255 : 0);
    }
    ExpectValidationClean(device);
}

TEST(DeviceResources, AUniformSetRefusesATextureOfAnotherType) {
    // Godot 4.8: the shader's reflected texture type is checked against every texture bound to it.
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    const ShaderReflection layout = Reflect(kTexturedQuad);
    ASSERT_EQ(layout.uniformSets.size(), 1u);
    EXPECT_EQ(layout.uniformSets[0][0].textureType, TextureType::Texture2D);
    EXPECT_EQ(layout.uniformSets[0][1].textureType, kNoTextureType); // the sampler
    const ShaderId shader = CreateShader(device, kTexturedQuad);
    ASSERT_TRUE(shader);

    TextureFormat arrayFormat = ColorFormat(1, 1, TextureUsage::Sampling);
    arrayFormat.textureType = TextureType::Texture2DArray;
    arrayFormat.arrayLayers = 2;
    const TextureId array = device.TextureCreate(arrayFormat, TextureView());
    ASSERT_TRUE(array);
    device.SetResourceName(array, "engine:test_array");
    const TextureId solid = SolidTexture(device, {0, 0, 0, 255});
    const SamplerId sampler = device.SamplerCreate(SamplerState());

    const std::array<Uniform, 3> wrong{IdsUniform(0, UniformType::Texture, {array}),
                                       IdsUniform(1, UniformType::Sampler, {sampler}),
                                       IdsUniform(2, UniformType::Texture, {solid, solid})};
    EXPECT_FALSE(device.UniformSetCreate(wrong, shader, 0));

    const std::array<Uniform, 3> right{IdsUniform(0, UniformType::Texture, {solid}),
                                       IdsUniform(1, UniformType::Sampler, {sampler}),
                                       IdsUniform(2, UniformType::Texture, {solid, solid})};
    EXPECT_TRUE(device.UniformSetCreate(right, shader, 0));
    ExpectValidationClean(device);
}
