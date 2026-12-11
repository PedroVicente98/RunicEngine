#pragma once

// The plain types of the render device (REN-1): formats, usages, handles and the descriptions the
// device builds resources from. They follow Godot's RenderingDevice (rendering_device_commons.h) in
// Runic names; no Vulkan type appears here.

#include "Math.hpp"

#include <cstddef>
#include <cstdint>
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
    R32Uint,
    R32Sfloat,
    R32G32Sfloat,
    R32G32B32Sfloat,
    R32G32B32A32Sfloat,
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

enum class PrimitiveTopology : std::uint8_t { Points, Lines, LineStrip, Triangles, TriangleStrip };
enum class CullMode : std::uint8_t { None, Front, Back };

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

struct TextureSpec {
    DataFormat format = DataFormat::R8G8B8A8Unorm;
    Extent size;
    TextureUsage usage = TextureUsage::None;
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
    friend bool operator==(const UniformBinding &, const UniformBinding &) = default;
};

// What a shader's stages declare, read from their SPIR-V when the shader is created (Godot's
// shader reflection): the uniform sets with their bindings in binding order, and the push
// constant block's size.
struct ShaderLayout {
    std::vector<std::vector<UniformBinding>> uniformSets; // index = the set number
    std::uint32_t pushConstantBytes = 0;
    friend bool operator==(const ShaderLayout &, const ShaderLayout &) = default;
};

// SPIR-V stages (vertex and fragment, or one compute stage). The layout is reflected, never given.
struct ShaderSpec {
    std::vector<ShaderStageCode> stages;
    std::string name;
};

// The resource a binding of a uniform set points at: a buffer, or a texture for StorageImage.
struct Uniform {
    std::uint32_t binding = 0;
    UniformType type = UniformType::UniformBuffer;
    BufferId buffer;
    TextureId texture;
};

struct VertexAttribute {
    std::uint32_t location = 0;
    DataFormat format = DataFormat::R32G32Sfloat;
    std::uint32_t offset = 0;
};

// One interleaved vertex buffer; no attributes means the shader makes its own vertices.
struct VertexLayout {
    std::uint32_t stride = 0;
    std::vector<VertexAttribute> attributes;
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
    bool depthTest = false;
    bool depthWrite = false;
    std::string name;
};

struct ComputePipelineSpec {
    ShaderId shader;
    std::string name;
};

struct FramebufferSpec {
    std::vector<TextureId> attachments; // color attachments in order, then an optional depth one
    std::string name;
};

// A label color, as RenderDoc and the validation layers show it.
using LabelColor = Math::Vec4;
using ClearColor = Math::Vec4;

} // namespace Runic::Renderer
