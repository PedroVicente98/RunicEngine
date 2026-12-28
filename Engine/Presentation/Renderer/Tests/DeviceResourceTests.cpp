// REN-3's device additions, Godot's RenderingDevice features the scene renderer needs: texture
// views (an sRGB view of RGBA8 memory), array textures and their slices, samplers apart from their
// textures, descriptor arrays, index buffers, several vertex buffers, a depth attachment, depth
// testing, and specialization constants.

#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "RendererTestFillShaders.hpp"
#include "RendererTestQuadShaders.hpp"
#include "RendererTestShaders.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <optional>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

constexpr Extent kTarget{4, 4};
constexpr std::size_t kRgba = 4;

std::array<std::uint8_t, kRgba> PixelAt(const std::vector<std::byte> &pixels, std::uint32_t x,
                                        std::uint32_t y, std::uint32_t width) {
    std::array<std::uint8_t, kRgba> pixel{};
    std::memcpy(pixel.data(), pixels.data() + (static_cast<std::size_t>(y) * width + x) * kRgba, kRgba);
    return pixel;
}

// A 1 x 1 RGBA8 texture of one color.
TextureId SolidTexture(RenderDevice &device, std::array<std::uint8_t, kRgba> color) {
    TextureSpec spec;
    spec.size = {1, 1};
    spec.usage = TextureUsage::Sampling | TextureUsage::CanCopyFrom;
    spec.viewFormats = {DataFormat::R8G8B8A8Unorm, DataFormat::R8G8B8A8Srgb};
    spec.name = "engine:test_solid";
    spec.initialData = {std::as_bytes(std::span(color))};
    return device.CreateTexture(spec);
}

} // namespace

TEST(DeviceResources, AnSrgbViewDecodesTheSameMemory) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    const TextureId texture = SolidTexture(device, {188, 0, 0, 255});
    ASSERT_TRUE(texture);
    TextureViewSpec viewSpec;
    viewSpec.format = DataFormat::R8G8B8A8Srgb;
    EXPECT_TRUE(device.CreateTextureView(texture, viewSpec));
    TextureViewSpec foreign;
    foreign.format = DataFormat::R16G16B16A16Sfloat;
    EXPECT_FALSE(device.CreateTextureView(texture, foreign));
    EXPECT_EQ(device.GetTextureSpec(texture).size, (Extent{1, 1}));
    ExpectValidationClean(device);
}

TEST(DeviceResources, AnArrayTextureKeepsEachLayer) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    const std::array<std::uint8_t, kRgba> first{1, 2, 3, 4}, second{5, 6, 7, 8};
    TextureSpec spec;
    spec.type = TextureType::Texture2DArray;
    spec.size = {1, 1};
    spec.arrayLayers = 2;
    spec.usage = TextureUsage::Sampling | TextureUsage::CanCopyFrom | TextureUsage::CanUpdate;
    spec.initialData = {std::as_bytes(std::span(first)), std::as_bytes(std::span(second))};
    spec.name = "engine:test_layers";
    const TextureId texture = device.CreateTexture(spec);
    ASSERT_TRUE(texture);
    EXPECT_EQ(std::to_integer<int>(device.GetTextureData(texture, 1)[0]), 5);
    const std::array<std::uint8_t, kRgba> replaced{9, 9, 9, 9};
    ASSERT_TRUE(device.UpdateTexture(texture, 0, std::as_bytes(std::span(replaced))));
    EXPECT_EQ(std::to_integer<int>(device.GetTextureData(texture, 0)[0]), 9);
    EXPECT_EQ(std::to_integer<int>(device.GetTextureData(texture, 1)[0]), 5);
    TextureViewSpec slice;
    slice.baseLayer = 1;
    slice.layerCount = 1;
    slice.type = TextureType::Texture2D;
    EXPECT_TRUE(device.CreateTextureView(texture, slice));
    ExpectValidationClean(device);
}

TEST(DeviceResources, DrawsAnIndexedTexturedQuadWithDepthAndASpecializationConstant) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    const ShaderId shader = device.CreateShader(*kTexturedQuad.Spec());
    ASSERT_TRUE(shader);
    const ShaderLayout layout = device.GetShaderLayout(shader);
    ASSERT_EQ(layout.uniformSets.size(), 1u);
    ASSERT_EQ(layout.uniformSets[0].size(), 3u);
    EXPECT_EQ(layout.uniformSets[0][0].type, UniformType::Texture);
    EXPECT_EQ(layout.uniformSets[0][1].type, UniformType::Sampler);
    EXPECT_EQ(layout.uniformSets[0][2].arraySize, 2u);
    EXPECT_EQ(layout.vertexInputMask, 0b11u); // locations 0 (position) and 1 (uv)

    const TextureId color = device.CreateTexture(
        {DataFormat::R8G8B8A8Unorm, kTarget, TextureUsage::ColorAttachment | TextureUsage::CanCopyFrom,
         "engine:test_color"});
    TextureSpec depthSpec{DataFormat::D32Sfloat, kTarget, TextureUsage::DepthStencilAttachment,
                          "engine:test_depth"};
    const TextureId depth = device.CreateTexture(depthSpec);
    const FramebufferId framebuffer = device.CreateFramebuffer({{color, depth}, "engine:test_fb"});
    ASSERT_TRUE(framebuffer);
    EXPECT_EQ(device.GetFramebufferFormat(framebuffer).depth, DataFormat::D32Sfloat);

    RenderPipelineSpec pipelineSpec;
    pipelineSpec.shader = shader;
    pipelineSpec.framebufferFormat = device.GetFramebufferFormat(framebuffer);
    pipelineSpec.vertexLayout.attributes = {
        {0, DataFormat::R32G32Sfloat, 0, 0, 2 * sizeof(float)},
        {1, DataFormat::R32G32Sfloat, 0, 1, 2 * sizeof(float)},
    };
    pipelineSpec.depthTest = true;
    pipelineSpec.depthWrite = true;
    pipelineSpec.depthCompare = CompareOp::Less;
    pipelineSpec.specializationConstants = {{0, 1}}; // swap red and blue
    pipelineSpec.name = "engine:test_quad";
    const RenderPipelineId pipeline = device.CreateRenderPipeline(pipelineSpec);
    ASSERT_TRUE(pipeline);

    // Positions and uvs in two buffers, four corners drawn as two indexed triangles.
    const std::array<float, 8> positions{-1, -1, 1, -1, -1, 1, 1, 1};
    const std::array<float, 8> uvs{0, 0, 1, 0, 0, 1, 1, 1};
    const std::array<std::uint16_t, 6> indices{0, 1, 2, 2, 1, 3};
    const BufferId positionBuffer = device.CreateBuffer(
        {sizeof(positions), BufferUsage::Vertex, "engine:test_positions", std::as_bytes(std::span(positions))});
    const BufferId uvBuffer =
        device.CreateBuffer({sizeof(uvs), BufferUsage::Vertex, "engine:test_uvs", std::as_bytes(std::span(uvs))});
    const BufferId indexBuffer = device.CreateBuffer(
        {sizeof(indices), BufferUsage::Index, "engine:test_indices", std::as_bytes(std::span(indices))});

    const TextureId red = SolidTexture(device, {200, 0, 0, 255});
    const TextureId black = SolidTexture(device, {0, 0, 0, 255});
    const TextureId green = SolidTexture(device, {0, 40, 0, 255});
    const SamplerId sampler = device.CreateSampler({});
    ASSERT_TRUE(sampler);
    Uniform textureUniform{0, UniformType::Texture, {}, red, {}, {}, {}};
    Uniform samplerUniform{1, UniformType::Sampler, {}, {}, sampler, {}, {}};
    Uniform arrayUniform{2, UniformType::Texture, {}, {}, {}, {black, green}, {}};
    const std::array<Uniform, 3> uniforms{textureUniform, samplerUniform, arrayUniform};
    // Made for another shader with the same set layout: it binds to this pipeline (Godot's rule).
    const ShaderId twin = device.CreateShader(*kTexturedQuad.Spec());
    const UniformSetId set = device.CreateUniformSet(uniforms, twin, 0);
    ASSERT_TRUE(set);

    // The quad at depth 0.5 passes the depth test against the cleared 1.0.
    const ClearColor clear{0.0f, 0.0f, 0.0f, 1.0f};
    const DrawListId list = device.DrawListBegin(framebuffer, AttachmentLoad::Clear, {&clear, 1}, 1.0f);
    device.DrawListBindRenderPipeline(list, pipeline);
    device.DrawListBindUniformSet(list, set, 0);
    const std::array<BufferId, 2> vertexBuffers{positionBuffer, uvBuffer};
    device.DrawListBindVertexBuffers(list, vertexBuffers);
    device.DrawListBindIndexBuffer(list, indexBuffer, IndexFormat::Uint16);
    const float nearDepth = 0.5f;
    device.DrawListSetPushConstant(list, Bytes(nearDepth));
    device.DrawListDrawIndexed(list, static_cast<std::uint32_t>(indices.size()));
    device.DrawListEnd();
    device.Flush();

    const std::vector<std::byte> pixels = device.GetTextureData(color);
    const std::array<std::uint8_t, kRgba> pixel = PixelAt(pixels, 2, 2, kTarget.width);
    EXPECT_EQ(pixel[0], 0);   // red moved to blue by the specialization constant
    EXPECT_EQ(pixel[1], 40);  // the array's second texture added
    EXPECT_EQ(pixel[2], 200);
    ExpectValidationClean(device);
}

TEST(DeviceResources, AComputePipelineTakesASpecializationConstant) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;
    const ShaderId shader = device.CreateShader(*kFill.Spec());
    ASSERT_TRUE(shader);
    constexpr std::uint32_t kValue = 77;
    constexpr std::uint32_t kCount = 4;
    const ComputePipelineId pipeline =
        device.CreateComputePipeline({shader, "engine:test_fill", {{0, kValue}}});
    ASSERT_TRUE(pipeline);
    const BufferId buffer =
        device.CreateBuffer({kCount * sizeof(std::uint32_t), BufferUsage::Storage, "engine:test_values", {}});
    const Uniform uniform{0, UniformType::StorageBuffer, buffer, {}, {}, {}, {}};
    const UniformSetId set = device.CreateUniformSet({&uniform, 1}, shader, 0);
    const ComputeListId list = device.ComputeListBegin();
    device.ComputeListBindComputePipeline(list, pipeline);
    device.ComputeListBindUniformSet(list, set, 0);
    device.ComputeListDispatch(list, kCount, 1, 1);
    device.ComputeListEnd();
    const std::vector<std::byte> data = device.GetBufferData(buffer);
    std::array<std::uint32_t, kCount> values{};
    std::memcpy(values.data(), data.data(), sizeof(values));
    for (const std::uint32_t value : values) {
        EXPECT_EQ(value, kValue);
    }
    ExpectValidationClean(device);
}

TEST(DeviceResources, ASamplerCanCompare) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    SamplerSpec spec;
    spec.magFilter = SamplerFilter::Linear;
    spec.minFilter = SamplerFilter::Linear;
    spec.enableCompare = true;
    spec.compareOp = CompareOp::Less;
    spec.name = "engine:test_shadow_sampler";
    const SamplerId sampler = test.device->CreateSampler(spec);
    EXPECT_TRUE(sampler);
    test.device->Free(sampler);
    ExpectValidationClean(*test.device);
}

namespace {

constexpr Extent kSmall{16, 16};

// The test triangle shader (positions at location 0, a tint at set 0) drawn as one triangle that
// covers the whole target, into a fresh RGBA8 target; returns its pixels.
std::vector<std::byte> DrawCoveringTriangle(RenderDevice &device, bool wireframe, std::optional<Region> scissor) {
    const ShaderId shader = device.CreateShader(*kTriangle.Spec());
    const TextureId color = device.CreateTexture(
        {DataFormat::R8G8B8A8Unorm, kSmall, TextureUsage::ColorAttachment | TextureUsage::CanCopyFrom,
         "engine:test_color"});
    const FramebufferId framebuffer = device.CreateFramebuffer({{color}, "engine:test_fb"});
    RenderPipelineSpec spec;
    spec.shader = shader;
    spec.framebufferFormat = device.GetFramebufferFormat(framebuffer);
    spec.vertexLayout = {{{0, DataFormat::R32G32Sfloat, 0, 0, 2 * sizeof(float)}}};
    spec.wireframe = wireframe;
    spec.name = "engine:test_triangle";
    const RenderPipelineId pipeline = device.CreateRenderPipeline(spec);
    EXPECT_TRUE(pipeline);
    const std::array<float, 6> positions{-1.0f, -1.0f, 3.0f, -1.0f, -1.0f, 3.0f};
    const BufferId vertices = device.CreateBuffer(
        {sizeof(positions), BufferUsage::Vertex, "engine:test_vertices", std::as_bytes(std::span(positions))});
    const Runic::Math::Vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};
    const BufferId tintBuffer = device.CreateBuffer({sizeof(tint), BufferUsage::Uniform, "engine:test_tint", Bytes(tint)});
    const Uniform uniform{0, UniformType::UniformBuffer, tintBuffer, {}};
    const UniformSetId set = device.CreateUniformSet({&uniform, 1}, shader, 0);
    const ClearColor clear{0.0f, 0.0f, 0.0f, 1.0f};
    const DrawListId list = device.DrawListBegin(framebuffer, AttachmentLoad::Clear, {&clear, 1});
    if (scissor) {
        device.DrawListEnableScissor(list, *scissor);
    }
    device.DrawListBindRenderPipeline(list, pipeline);
    device.DrawListBindUniformSet(list, set, 0);
    device.DrawListBindVertexBuffer(list, vertices);
    device.DrawListDraw(list, 3);
    device.DrawListEnd();
    device.Flush();
    return device.GetTextureData(color);
}

} // namespace

// REN-4 (the overlay's clipped widgets): a scissor keeps drawing inside its rectangle.
TEST(DeviceResources, DrawsOnlyInsideTheScissor) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    const std::vector<std::byte> pixels =
        DrawCoveringTriangle(*test.device, false, Region{0, 0, {kSmall.width / 2, kSmall.height / 2}});
    EXPECT_EQ(PixelAt(pixels, 2, 2, kSmall.width)[0], 255);
    EXPECT_EQ(PixelAt(pixels, 12, 12, kSmall.width)[0], 0);
    EXPECT_EQ(PixelAt(pixels, 12, 2, kSmall.width)[0], 0);
    ExpectValidationClean(*test.device);
}

// REN-4 (the wireframe view mode): a wireframe pipeline draws a triangle's edges, not its inside.
TEST(DeviceResources, AWireframePipelineDrawsEdges) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    const std::vector<std::byte> filled = DrawCoveringTriangle(*test.device, false, std::nullopt);
    EXPECT_EQ(PixelAt(filled, 4, 4, kSmall.width)[0], 255);
    const std::vector<std::byte> wire = DrawCoveringTriangle(*test.device, true, std::nullopt);
    EXPECT_EQ(PixelAt(wire, 4, 4, kSmall.width)[0], 0) << "inside the triangle, away from its edges";
    ExpectValidationClean(*test.device);
}

TEST(DeviceResources, AUniformSetRefusesATextureOfAnotherType) {
    // Godot 4.8: the shader's reflected texture type is checked against every texture bound to it.
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    RenderDevice &device = *test.device;

    const ShaderId shader = device.CreateShader(*kTexturedQuad.Spec());
    ASSERT_TRUE(shader);
    const ShaderLayout layout = device.GetShaderLayout(shader);
    ASSERT_EQ(layout.uniformSets.size(), 1u);
    EXPECT_EQ(layout.uniformSets[0][0].textureType, TextureType::Texture2D);
    EXPECT_EQ(layout.uniformSets[0][1].textureType, std::nullopt); // the sampler

    TextureSpec arraySpec;
    arraySpec.size = {1, 1};
    arraySpec.type = TextureType::Texture2DArray;
    arraySpec.arrayLayers = 2;
    arraySpec.usage = TextureUsage::Sampling;
    arraySpec.name = "engine:test_array";
    const TextureId array = device.CreateTexture(arraySpec);
    ASSERT_TRUE(array);
    const TextureId solid = SolidTexture(device, {0, 0, 0, 255});
    const SamplerId sampler = device.CreateSampler({});

    const std::array<Uniform, 3> wrong{Uniform{0, UniformType::Texture, {}, array, {}, {}, {}},
                                       Uniform{1, UniformType::Sampler, {}, {}, sampler, {}, {}},
                                       Uniform{2, UniformType::Texture, {}, {}, {}, {solid, solid}, {}}};
    EXPECT_FALSE(device.CreateUniformSet(wrong, shader, 0));

    const std::array<Uniform, 3> right{Uniform{0, UniformType::Texture, {}, solid, {}, {}, {}},
                                       Uniform{1, UniformType::Sampler, {}, {}, sampler, {}, {}},
                                       Uniform{2, UniformType::Texture, {}, {}, {}, {solid, solid}, {}}};
    EXPECT_TRUE(device.CreateUniformSet(right, shader, 0));
    ExpectValidationClean(device);
}
