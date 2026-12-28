#pragma once

// The plain types of the render device (REN-1): formats, usages, handles and the descriptions the
// device builds resources from. They follow Godot's RenderingDevice (rendering_device_commons.h) in
// Runic names; no Vulkan type appears here.

#include "Math.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace Runic::Renderer {

// ---- flags -----------------------------------------------------------------------------------------

// Enables |, & and HasAll on an enum class of bits that opts in with RUNIC_RENDERER_FLAGS.
template <class E> struct IsFlagEnum : std::false_type {};

template <class E>
    requires IsFlagEnum<E>::value
constexpr E operator|(E a, E b) {
    using U = std::underlying_type_t<E>;
    return static_cast<E>(static_cast<U>(a) | static_cast<U>(b));
}
template <class E>
    requires IsFlagEnum<E>::value
constexpr E operator&(E a, E b) {
    using U = std::underlying_type_t<E>;
    return static_cast<E>(static_cast<U>(a) & static_cast<U>(b));
}
// True when every bit of wanted is set in value.
template <class E>
    requires IsFlagEnum<E>::value
constexpr bool HasAll(E value, E wanted) {
    return (value & wanted) == wanted;
}

#define RUNIC_RENDERER_FLAGS(E)                                                                    \
    template <> struct IsFlagEnum<E> : std::true_type {}

// ---- formats ---------------------------------------------------------------------------------------

// The pixel and vertex formats the device knows today; later rungs add Godot's others as they need
// them.
enum class DataFormat : std::uint8_t {
    Undefined,
    R8G8B8A8Unorm,
    R8G8B8A8Srgb,
    B8G8R8A8Unorm,
    B8G8R8A8Srgb,
    R16G16B16A16Sfloat,
    R8Unorm,
    R8G8Unorm,
    R16Unorm,
    R16Sfloat,
    R16G16Unorm,
    R16G16Sfloat,
    R16G16B16A16Unorm,
    A2B10G10R10UnormPack32,
    R32Uint,
    R32G32Uint,
    R32G32B32A32Uint,
    R32Sfloat,
    R32G32Sfloat,
    R32G32B32Sfloat,
    R32G32B32A32Sfloat,
    D16Unorm,
    D32Sfloat,
};

// Bytes of one pixel (or one vertex attribute) in the format; 0 for Undefined.
std::uint32_t FormatBytes(DataFormat format);
bool IsDepthFormat(DataFormat format);

// ---- usages ----------------------------------------------------------------------------------------

enum class BufferUsage : std::uint32_t {
    None = 0,
    CopyFrom = 1u << 0,
    CopyTo = 1u << 1,
    Uniform = 1u << 2,
    Storage = 1u << 3,
    Vertex = 1u << 4,
    Index = 1u << 5,
    Indirect = 1u << 6,
};
RUNIC_RENDERER_FLAGS(BufferUsage);

enum class TextureUsage : std::uint32_t {
    None = 0,
    Sampling = 1u << 0,
    ColorAttachment = 1u << 1,
    DepthStencilAttachment = 1u << 2,
    Storage = 1u << 3,
    CanUpdate = 1u << 4,
    CanCopyFrom = 1u << 5,
    CanCopyTo = 1u << 6,
};
RUNIC_RENDERER_FLAGS(TextureUsage);

enum class ShaderStage : std::uint8_t { Vertex, Fragment, Compute };

enum class ShaderStages : std::uint32_t {
    None = 0,
    Vertex = 1u << 0,
    Fragment = 1u << 1,
    Compute = 1u << 2,
};
RUNIC_RENDERER_FLAGS(ShaderStages);

// What a shader binding holds. A shader's layout (reflected from its SPIR-V) may name any of them;
// uniform sets of samplers and sampled textures arrive with REN-3's storage.
enum class UniformType : std::uint8_t {
    UniformBuffer,
    StorageBuffer,
    StorageImage,
    Sampler,
    Texture,            // a sampled image without its sampler
    SamplerWithTexture, // a combined image sampler (GLSL sampler2D...)
};

// What a texture is (Godot's TextureType): its dimensions and how its layers are addressed.
enum class TextureType : std::uint8_t { Texture2D, Texture2DArray, Texture3D, TextureCube, TextureCubeArray };

enum class PrimitiveTopology : std::uint8_t { Points, Lines, LineStrip, Triangles, TriangleStrip };
enum class CullMode : std::uint8_t { None, Front, Back };
enum class FrontFace : std::uint8_t { Clockwise, CounterClockwise };
enum class CompareOp : std::uint8_t { Never, Less, Equal, LessOrEqual, Greater, NotEqual, GreaterOrEqual, Always };
enum class BlendFactor : std::uint8_t { Zero, One, SrcAlpha, OneMinusSrcAlpha, DstAlpha, OneMinusDstAlpha, DstColor };
enum class BlendOp : std::uint8_t { Add, Subtract, ReverseSubtract, Min, Max };
enum class IndexFormat : std::uint8_t { Uint16, Uint32 };
enum class VertexFrequency : std::uint8_t { Vertex, Instance };

// How a sampler reads a texture (Godot's SamplerState enums).
enum class SamplerFilter : std::uint8_t { Nearest, Linear };
enum class SamplerRepeat : std::uint8_t { Repeat, MirroredRepeat, ClampToEdge, ClampToBorder };
enum class SamplerBorderColor : std::uint8_t { TransparentBlack, OpaqueBlack, OpaqueWhite };

// What a draw list does with an attachment's contents when it starts.
enum class AttachmentLoad : std::uint8_t { Clear, Keep, Discard };

// ---- handles ---------------------------------------------------------------------------------------

// A device object, valid until freed. 0 is no object. A handle names its slot and the slot's
// generation, so a freed handle is never mistaken for a newer object.
template <class Tag> struct DeviceHandle {
    std::uint64_t value = 0;

    constexpr explicit operator bool() const { return value != 0; }
    friend constexpr bool operator==(DeviceHandle, DeviceHandle) = default;
};

using BufferId = DeviceHandle<struct BufferTag>;
using TextureId = DeviceHandle<struct TextureTag>;
using ShaderId = DeviceHandle<struct ShaderTag>;
using UniformSetId = DeviceHandle<struct UniformSetTag>;
using RenderPipelineId = DeviceHandle<struct RenderPipelineTag>;
using ComputePipelineId = DeviceHandle<struct ComputePipelineTag>;
using FramebufferId = DeviceHandle<struct FramebufferTag>;
using ScreenId = DeviceHandle<struct ScreenTag>;
using DrawListId = DeviceHandle<struct DrawListTag>;
using ComputeListId = DeviceHandle<struct ComputeListTag>;
using SamplerId = DeviceHandle<struct SamplerTag>;

// ---- descriptions ----------------------------------------------------------------------------------

struct Extent {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    friend constexpr bool operator==(Extent, Extent) = default;
};

struct BufferSpec {
    std::uint64_t size = 0;
    BufferUsage usage = BufferUsage::None;
    std::string name;                       // the GPU debug name (tools such as RenderDoc show it)
    std::span<const std::byte> initialData; // copied before the frame's first command; may be empty
};

// A texture (Godot's TextureFormat). A view of it in another format (CreateTextureView) needs that
// format among viewFormats: Godot's shareable formats, such as the sRGB view of an RGBA8 texture.
struct TextureSpec {
    DataFormat format = DataFormat::R8G8B8A8Unorm;
    Extent size;
    TextureUsage usage = TextureUsage::None;
    std::string name;
    TextureType type = TextureType::Texture2D;
    std::uint32_t depth = 1;       // Texture3D only
    std::uint32_t arrayLayers = 1; // 6 per cube
    std::uint32_t mipmaps = 1;
    std::vector<DataFormat> viewFormats{};
    // Each layer's first mipmap, tightly packed (size.width * size.height * depth * FormatBytes);
    // empty, or one span per layer. Uploaded before the frame's first command.
    std::vector<std::span<const std::byte>> initialData{};
};

// A view of a texture (Godot's TextureView and texture_create_shared_from_slice): the same memory
// read in another format among the texture's viewFormats, or a range of its layers and mipmaps.
struct TextureViewSpec {
    DataFormat format = DataFormat::Undefined; // Undefined: the texture's own format
    std::uint32_t baseLayer = 0;
    std::uint32_t layerCount = 0; // 0: every layer from baseLayer
    std::uint32_t baseMipmap = 0;
    std::uint32_t mipmapCount = 0; // 0: every mipmap from baseMipmap
    std::optional<TextureType> type{}; // how the view is addressed (a layer of an array as a 2D...)
    std::string name;
};

// Godot's SamplerState.
struct SamplerSpec {
    SamplerFilter magFilter = SamplerFilter::Nearest;
    SamplerFilter minFilter = SamplerFilter::Nearest;
    SamplerFilter mipFilter = SamplerFilter::Nearest;
    SamplerRepeat repeatU = SamplerRepeat::ClampToEdge;
    SamplerRepeat repeatV = SamplerRepeat::ClampToEdge;
    SamplerRepeat repeatW = SamplerRepeat::ClampToEdge;
    float lodBias = 0.0f;
    bool useAnisotropy = false;
    float anisotropyMax = 1.0f;
    bool enableCompare = false;
    CompareOp compareOp = CompareOp::Always;
    float minLod = 0.0f;
    float maxLod = 1e20f; // every mipmap
    SamplerBorderColor borderColor = SamplerBorderColor::OpaqueBlack;
    std::string name;
};

struct ShaderStageCode {
    ShaderStage stage = ShaderStage::Vertex;
    std::span<const std::uint32_t> spirv; // copied by CreateShader
};

// One binding of a uniform set, as the shader declares it (reflected from its SPIR-V).
struct UniformBinding {
    std::uint32_t binding = 0;
    UniformType type = UniformType::UniformBuffer;
    ShaderStages stages = ShaderStages::None;
    bool writable = true; // a storage buffer or image the shader writes (false: read only)
    std::uint32_t arraySize = 1;
    // For a texture, sampler with texture or storage image: the texture type the shader declares, which every
    // texture bound to it must have (Godot 4.8's texture_type; std::nullopt for the other uniforms).
    std::optional<TextureType> textureType;
    friend bool operator==(const UniformBinding &, const UniformBinding &) = default;
};

// What a shader's stages declare, read from their SPIR-V when the shader is created (Godot's
// shader reflection): the uniform sets with their bindings in binding order, the push constant
// block's size, and the vertex stage's input locations (bit n set: location n is read; Godot's
// vertex_input_mask), so a pipeline binds only the attributes its shader reads.
struct ShaderLayout {
    std::vector<std::vector<UniformBinding>> uniformSets; // index = the set number
    std::uint32_t pushConstantBytes = 0;
    std::uint64_t vertexInputMask = 0;
    friend bool operator==(const ShaderLayout &, const ShaderLayout &) = default;
};

// SPIR-V stages (vertex and fragment, or one compute stage). The layout is reflected, never given.
struct ShaderSpec {
    std::vector<ShaderStageCode> stages;
    std::string name;
};

// What a binding of a uniform set points at: a buffer (UniformBuffer, StorageBuffer), a texture
// (StorageImage, Texture), a sampler (Sampler), or both (SamplerWithTexture). A binding declared as
// an array takes one texture (and sampler) per element in textures (and samplers).
struct Uniform {
    std::uint32_t binding = 0;
    UniformType type = UniformType::UniformBuffer;
    BufferId buffer{};
    TextureId texture{};
    SamplerId sampler{};
    std::vector<TextureId> textures{};
    std::vector<SamplerId> samplers{};
};

// One vertex input (Godot's VertexAttribute): read from vertex buffer `binding` (the index in
// DrawListBindVertexBuffers) every stride bytes, per vertex or per instance. Attributes of one
// binding share its stride and frequency.
struct VertexAttribute {
    std::uint32_t location = 0;
    DataFormat format = DataFormat::R32G32Sfloat;
    std::uint32_t offset = 0;
    std::uint32_t binding = 0;
    std::uint32_t stride = 0;
    VertexFrequency frequency = VertexFrequency::Vertex;
};

// The vertex inputs; none means the shader makes its own vertices.
struct VertexLayout {
    std::vector<VertexAttribute> attributes;
};

// A specialization constant a pipeline fixes (Godot's PipelineSpecializationConstant): the
// constant_id in the shader and its 32 bits (a bool, int, uint or float's bits).
struct SpecializationConstant {
    std::uint32_t constantId = 0;
    std::uint32_t bits = 0;
    friend bool operator==(const SpecializationConstant &, const SpecializationConstant &) = default;
};

// The color blending of one attachment (Godot's PipelineColorBlendState::Attachment).
struct ColorBlend {
    bool enable = false;
    BlendFactor srcColor = BlendFactor::One;
    BlendFactor dstColor = BlendFactor::Zero;
    BlendOp colorOp = BlendOp::Add;
    BlendFactor srcAlpha = BlendFactor::One;
    BlendFactor dstAlpha = BlendFactor::Zero;
    BlendOp alphaOp = BlendOp::Add;
    bool writeColor = true; // false: the attachment is not written (a depth-only pass)
};

// The attachments a pipeline draws into; a framebuffer or a screen has one.
struct FramebufferFormat {
    std::vector<DataFormat> colors;
    DataFormat depth = DataFormat::Undefined;
    friend bool operator==(const FramebufferFormat &, const FramebufferFormat &) = default;
};

struct RenderPipelineSpec {
    ShaderId shader;
    FramebufferFormat framebufferFormat;
    VertexLayout vertexLayout;
    PrimitiveTopology topology = PrimitiveTopology::Triangles;
    CullMode cull = CullMode::None;
    FrontFace frontFace = FrontFace::Clockwise; // Godot's default
    bool depthTest = false;
    bool depthWrite = false;
    CompareOp depthCompare = CompareOp::LessOrEqual;
    bool depthClamp = false;
    bool depthBias = false; // the slope and constant come from DrawListSetDepthBias
    bool wireframe = false; // triangles drawn as their edges (Godot's wireframe raster state)
    std::vector<ColorBlend> blend{}; // one per color attachment; empty: no blending, every channel written
    std::vector<SpecializationConstant> specializationConstants{};
    std::string name;
};

struct ComputePipelineSpec {
    ShaderId shader;
    std::string name;
    std::vector<SpecializationConstant> specializationConstants{};
};

struct FramebufferSpec {
    std::vector<TextureId> attachments; // color attachments in order, then an optional depth one
    std::string name;
};

// A pixel rectangle (a draw list's region).
struct Region {
    std::int32_t x = 0;
    std::int32_t y = 0;
    Extent size;
};

// A label color, as RenderDoc and the validation layers show it.
using LabelColor = Math::Vec4;
using ClearColor = Math::Vec4;

} // namespace Runic::Renderer
