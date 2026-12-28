/**************************************************************************/
/*  rendering_device_commons.h                                            */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_device_commons.h; rewritten in Runic types.
#pragma once

// The plain types of the render device: formats, usages, handles and the descriptions the device
// builds resources from. REN-1 wrote them from Godot's RenderingDevice; REN-6 (checkpoint 1) ports
// rendering_device_commons.h whole: every enum and state of it, in Runic names, with no Vulkan type.

#include "Math.hpp"

#include <bit>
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

// Godot's command_pool_reset_enabled: command pools are reset whole, so their buffers are not reset one by one.
inline constexpr bool kCommandPoolResetEnabled = true;

// ---- formats ---------------------------------------------------------------------------------------

// Godot's DataFormat, every format in its order (Vulkan's formats, named in Runic case). Undefined is
// Godot's DATA_FORMAT_MAX: no format.
enum class DataFormat : std::uint8_t {
    R4G4UnormPack8,
    R4G4B4A4UnormPack16,
    B4G4R4A4UnormPack16,
    R5G6B5UnormPack16,
    B5G6R5UnormPack16,
    R5G5B5A1UnormPack16,
    B5G5R5A1UnormPack16,
    A1R5G5B5UnormPack16,
    R8Unorm,
    R8Snorm,
    R8Uscaled,
    R8Sscaled,
    R8Uint,
    R8Sint,
    R8Srgb,
    R8G8Unorm,
    R8G8Snorm,
    R8G8Uscaled,
    R8G8Sscaled,
    R8G8Uint,
    R8G8Sint,
    R8G8Srgb,
    R8G8B8Unorm,
    R8G8B8Snorm,
    R8G8B8Uscaled,
    R8G8B8Sscaled,
    R8G8B8Uint,
    R8G8B8Sint,
    R8G8B8Srgb,
    B8G8R8Unorm,
    B8G8R8Snorm,
    B8G8R8Uscaled,
    B8G8R8Sscaled,
    B8G8R8Uint,
    B8G8R8Sint,
    B8G8R8Srgb,
    R8G8B8A8Unorm,
    R8G8B8A8Snorm,
    R8G8B8A8Uscaled,
    R8G8B8A8Sscaled,
    R8G8B8A8Uint,
    R8G8B8A8Sint,
    R8G8B8A8Srgb,
    B8G8R8A8Unorm,
    B8G8R8A8Snorm,
    B8G8R8A8Uscaled,
    B8G8R8A8Sscaled,
    B8G8R8A8Uint,
    B8G8R8A8Sint,
    B8G8R8A8Srgb,
    A8B8G8R8UnormPack32,
    A8B8G8R8SnormPack32,
    A8B8G8R8UscaledPack32,
    A8B8G8R8SscaledPack32,
    A8B8G8R8UintPack32,
    A8B8G8R8SintPack32,
    A8B8G8R8SrgbPack32,
    A2R10G10B10UnormPack32,
    A2R10G10B10SnormPack32,
    A2R10G10B10UscaledPack32,
    A2R10G10B10SscaledPack32,
    A2R10G10B10UintPack32,
    A2R10G10B10SintPack32,
    A2B10G10R10UnormPack32,
    A2B10G10R10SnormPack32,
    A2B10G10R10UscaledPack32,
    A2B10G10R10SscaledPack32,
    A2B10G10R10UintPack32,
    A2B10G10R10SintPack32,
    R16Unorm,
    R16Snorm,
    R16Uscaled,
    R16Sscaled,
    R16Uint,
    R16Sint,
    R16Sfloat,
    R16G16Unorm,
    R16G16Snorm,
    R16G16Uscaled,
    R16G16Sscaled,
    R16G16Uint,
    R16G16Sint,
    R16G16Sfloat,
    R16G16B16Unorm,
    R16G16B16Snorm,
    R16G16B16Uscaled,
    R16G16B16Sscaled,
    R16G16B16Uint,
    R16G16B16Sint,
    R16G16B16Sfloat,
    R16G16B16A16Unorm,
    R16G16B16A16Snorm,
    R16G16B16A16Uscaled,
    R16G16B16A16Sscaled,
    R16G16B16A16Uint,
    R16G16B16A16Sint,
    R16G16B16A16Sfloat,
    R32Uint,
    R32Sint,
    R32Sfloat,
    R32G32Uint,
    R32G32Sint,
    R32G32Sfloat,
    R32G32B32Uint,
    R32G32B32Sint,
    R32G32B32Sfloat,
    R32G32B32A32Uint,
    R32G32B32A32Sint,
    R32G32B32A32Sfloat,
    R64Uint,
    R64Sint,
    R64Sfloat,
    R64G64Uint,
    R64G64Sint,
    R64G64Sfloat,
    R64G64B64Uint,
    R64G64B64Sint,
    R64G64B64Sfloat,
    R64G64B64A64Uint,
    R64G64B64A64Sint,
    R64G64B64A64Sfloat,
    B10G11R11UfloatPack32,
    E5B9G9R9UfloatPack32,
    D16Unorm,
    X8D24UnormPack32,
    D32Sfloat,
    S8Uint,
    D16UnormS8Uint,
    D24UnormS8Uint,
    D32SfloatS8Uint,
    Bc1RgbUnormBlock,
    Bc1RgbSrgbBlock,
    Bc1RgbaUnormBlock,
    Bc1RgbaSrgbBlock,
    Bc2UnormBlock,
    Bc2SrgbBlock,
    Bc3UnormBlock,
    Bc3SrgbBlock,
    Bc4UnormBlock,
    Bc4SnormBlock,
    Bc5UnormBlock,
    Bc5SnormBlock,
    Bc6hUfloatBlock,
    Bc6hSfloatBlock,
    Bc7UnormBlock,
    Bc7SrgbBlock,
    Etc2R8G8B8UnormBlock,
    Etc2R8G8B8SrgbBlock,
    Etc2R8G8B8A1UnormBlock,
    Etc2R8G8B8A1SrgbBlock,
    Etc2R8G8B8A8UnormBlock,
    Etc2R8G8B8A8SrgbBlock,
    EacR11UnormBlock,
    EacR11SnormBlock,
    EacR11G11UnormBlock,
    EacR11G11SnormBlock,
    Astc4x4UnormBlock,
    Astc4x4SrgbBlock,
    Astc5x4UnormBlock,
    Astc5x4SrgbBlock,
    Astc5x5UnormBlock,
    Astc5x5SrgbBlock,
    Astc6x5UnormBlock,
    Astc6x5SrgbBlock,
    Astc6x6UnormBlock,
    Astc6x6SrgbBlock,
    Astc8x5UnormBlock,
    Astc8x5SrgbBlock,
    Astc8x6UnormBlock,
    Astc8x6SrgbBlock,
    Astc8x8UnormBlock,
    Astc8x8SrgbBlock,
    Astc10x5UnormBlock,
    Astc10x5SrgbBlock,
    Astc10x6UnormBlock,
    Astc10x6SrgbBlock,
    Astc10x8UnormBlock,
    Astc10x8SrgbBlock,
    Astc10x10UnormBlock,
    Astc10x10SrgbBlock,
    Astc12x10UnormBlock,
    Astc12x10SrgbBlock,
    Astc12x12UnormBlock,
    Astc12x12SrgbBlock,
    G8B8G8R8422Unorm,
    B8G8R8G8422Unorm,
    G8B8R83Plane420Unorm,
    G8B8R82Plane420Unorm,
    G8B8R83Plane422Unorm,
    G8B8R82Plane422Unorm,
    G8B8R83Plane444Unorm,
    R10X6UnormPack16,
    R10X6G10X6Unorm2Pack16,
    R10X6G10X6B10X6A10X6Unorm4Pack16,
    G10X6B10X6G10X6R10X6422Unorm4Pack16,
    B10X6G10X6R10X6G10X6422Unorm4Pack16,
    G10X6B10X6R10X63Plane420Unorm3Pack16,
    G10X6B10X6R10X62Plane420Unorm3Pack16,
    G10X6B10X6R10X63Plane422Unorm3Pack16,
    G10X6B10X6R10X62Plane422Unorm3Pack16,
    G10X6B10X6R10X63Plane444Unorm3Pack16,
    R12X4UnormPack16,
    R12X4G12X4Unorm2Pack16,
    R12X4G12X4B12X4A12X4Unorm4Pack16,
    G12X4B12X4G12X4R12X4422Unorm4Pack16,
    B12X4G12X4R12X4G12X4422Unorm4Pack16,
    G12X4B12X4R12X43Plane420Unorm3Pack16,
    G12X4B12X4R12X42Plane420Unorm3Pack16,
    G12X4B12X4R12X43Plane422Unorm3Pack16,
    G12X4B12X4R12X42Plane422Unorm3Pack16,
    G12X4B12X4R12X43Plane444Unorm3Pack16,
    G16B16G16R16422Unorm,
    B16G16R16G16422Unorm,
    G16B16R163Plane420Unorm,
    G16B16R162Plane420Unorm,
    G16B16R163Plane422Unorm,
    G16B16R162Plane422Unorm,
    G16B16R163Plane444Unorm,
    Astc4x4SfloatBlock,
    Astc5x4SfloatBlock,
    Astc5x5SfloatBlock,
    Astc6x5SfloatBlock,
    Astc6x6SfloatBlock,
    Astc8x5SfloatBlock,
    Astc8x6SfloatBlock,
    Astc8x8SfloatBlock,
    Astc10x5SfloatBlock,
    Astc10x6SfloatBlock,
    Astc10x8SfloatBlock,
    Astc10x10SfloatBlock,
    Astc12x10SfloatBlock,
    Astc12x12SfloatBlock,
    Undefined,
};
inline constexpr std::size_t kDataFormatCount = static_cast<std::size_t>(DataFormat::Undefined);

// Godot's ColorSpace: how a screen's colors are encoded.
enum class ColorSpace : std::uint8_t { Rec709Linear, Rec709NonlinearSrgb };

// Godot's BreadcrumbMarker: tags a GPU command with the pass it belongs to, so a dump after a lost
// device names the passes that ran. Shifted by 16 bits, so user data fits below (marker | n).
enum class BreadcrumbMarker : std::uint32_t {
    None = 0,
    ReflectionProbes = 1u << 16u,
    SkyPass = 2u << 16u,
    LightmapperPass = 3u << 16u,
    ShadowPassDirectional = 4u << 16u,
    ShadowPassCube = 5u << 16u,
    OpaquePass = 6u << 16u,
    AlphaPass = 7u << 16u,
    TransparentPass = 8u << 16u,
    PostProcessingPass = 9u << 16u,
    BlitPass = 10u << 16u,
    UiPass = 11u << 16u,
    DebugPass = 12u << 16u,
};

// Godot's ID that names no object (INVALID_ID).
inline constexpr int kInvalidId = -1;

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

// Godot's TextureUsageBits, at Godot's bit positions.
enum class TextureUsage : std::uint32_t {
    None = 0,
    Sampling = 1u << 0,
    ColorAttachment = 1u << 1,
    DepthStencilAttachment = 1u << 2,
    Storage = 1u << 3,
    StorageAtomic = 1u << 4,
    CpuRead = 1u << 5,
    CanUpdate = 1u << 6,
    CanCopyFrom = 1u << 7,
    CanCopyTo = 1u << 8,
    InputAttachment = 1u << 9,
    VrsAttachment = 1u << 10,
    // Not backed by memory: it lives only in the tile cache (a depth buffer not needed after the color
    // output, an MSAA surface resolved at once). Never copied from or to, and sampled only by subpasses.
    Transient = 1u << 11,
    DepthResolveAttachment = 1u << 12,
};
RUNIC_RENDERER_FLAGS(TextureUsage);

// Godot's ShaderStage; ShaderStages holds one bit per stage (1 << stage), as Godot's _BIT values.
enum class ShaderStage : std::uint8_t {
    Vertex,
    Fragment,
    TesselationControl,
    TesselationEvaluation,
    Compute,
    Raygen,
    AnyHit,
    ClosestHit,
    Miss,
    Intersection,
};
inline constexpr std::size_t kShaderStageCount = static_cast<std::size_t>(ShaderStage::Intersection) + 1;

enum class ShaderStages : std::uint32_t {
    None = 0,
    Vertex = 1u << static_cast<unsigned>(ShaderStage::Vertex),
    Fragment = 1u << static_cast<unsigned>(ShaderStage::Fragment),
    TesselationControl = 1u << static_cast<unsigned>(ShaderStage::TesselationControl),
    TesselationEvaluation = 1u << static_cast<unsigned>(ShaderStage::TesselationEvaluation),
    Compute = 1u << static_cast<unsigned>(ShaderStage::Compute),
    Raygen = 1u << static_cast<unsigned>(ShaderStage::Raygen),
    AnyHit = 1u << static_cast<unsigned>(ShaderStage::AnyHit),
    ClosestHit = 1u << static_cast<unsigned>(ShaderStage::ClosestHit),
    Miss = 1u << static_cast<unsigned>(ShaderStage::Miss),
    Intersection = 1u << static_cast<unsigned>(ShaderStage::Intersection),
};
RUNIC_RENDERER_FLAGS(ShaderStages);

// The bit of one stage.
constexpr ShaderStages StageBit(ShaderStage stage) {
    return static_cast<ShaderStages>(1u << static_cast<unsigned>(stage));
}

// Godot's ShaderLanguage, ShaderLanguageVersion and ShaderSpirvVersion: what a shader's source is
// written in and which SPIR-V it targets (major << 16 | minor << 8 for SPIR-V, Vulkan's version packing
// for the Vulkan environments).
enum class ShaderLanguage : std::uint8_t { Glsl, Hlsl };
enum class ShaderLanguageVersion : std::uint32_t {
    Vulkan10 = (1u << 22),
    Vulkan11 = (1u << 22) | (1u << 12),
    Vulkan12 = (1u << 22) | (2u << 12),
    Vulkan13 = (1u << 22) | (3u << 12),
    Vulkan14 = (1u << 22) | (4u << 12),
    OpenGl450 = 450,
};
enum class ShaderSpirvVersion : std::uint32_t {
    Spirv10 = (1u << 16),
    Spirv11 = (1u << 16) | (1u << 8),
    Spirv12 = (1u << 16) | (2u << 8),
    Spirv13 = (1u << 16) | (3u << 8),
    Spirv14 = (1u << 16) | (4u << 8),
    Spirv15 = (1u << 16) | (5u << 8),
    Spirv16 = (1u << 16) | (6u << 8),
};

// The uniform sets one shader may declare (Godot's MAX_UNIFORM_SETS).
inline constexpr std::uint32_t kMaxUniformSets = 16;

// What a shader binding holds (Godot's UniformType, in its order).
enum class UniformType : std::uint8_t {
    Sampler,                  // a sampler alone (GLSL sampler)
    SamplerWithTexture,       // a combined image sampler (GLSL sampler2D...)
    Texture,                  // a sampled image without its sampler (GLSL texture2D...)
    StorageImage,             // Godot's UNIFORM_TYPE_IMAGE (GLSL image2D...)
    TextureBuffer,            // a uniform texel buffer (GLSL textureBuffer)
    SamplerWithTextureBuffer, // a texel buffer with a sampler (GLSL samplerBuffer)
    ImageBuffer,              // a storage texel buffer (GLSL imageBuffer)
    UniformBuffer,
    StorageBuffer,
    InputAttachment,       // a subpass input
    UniformBufferDynamic,  // a uniform buffer made with the dynamic persistent usage
    StorageBufferDynamic,  // a storage buffer made with the dynamic persistent usage
    AccelerationStructure, // a ray tracing BVH (top and bottom levels)
};
inline constexpr std::size_t kUniformTypeCount = static_cast<std::size_t>(UniformType::AccelerationStructure) + 1;

// What a texture is (Godot's TextureType, in its order, which is Vulkan's image view types): its
// dimensions and how its layers are addressed.
enum class TextureType : std::uint8_t {
    Texture1D,
    Texture2D,
    Texture3D,
    TextureCube,
    Texture1DArray,
    Texture2DArray,
    TextureCubeArray,
};
inline constexpr std::size_t kTextureTypeCount = static_cast<std::size_t>(TextureType::TextureCubeArray) + 1;

// Godot's TextureSamples: the samples per pixel of a multisampled texture.
enum class TextureSamples : std::uint8_t { Samples1, Samples2, Samples4, Samples8, Samples16, Samples32, Samples64 };
inline constexpr std::size_t kTextureSamplesCount = static_cast<std::size_t>(TextureSamples::Samples64) + 1;

// Godot's TextureSwizzle: what a view's channel reads.
enum class TextureSwizzle : std::uint8_t { Identity, Zero, One, R, G, B, A };

// Godot's TextureSliceType: how a shared slice of a texture is addressed.
enum class TextureSliceType : std::uint8_t { Slice2D, SliceCubemap, Slice3D, Slice2DArray };

// Godot's RenderPrimitive.
enum class PrimitiveTopology : std::uint8_t {
    Points,
    Lines,
    LinesWithAdjacency,
    LineStrip,
    LineStripWithAdjacency,
    Triangles,
    TrianglesWithAdjacency,
    TriangleStrip,
    TriangleStripWithAdjacency,
    TriangleStripWithRestartIndex,
    TesselationPatch,
};
// Godot's PolygonCullMode and PolygonFrontFace.
enum class CullMode : std::uint8_t { None, Front, Back };
enum class FrontFace : std::uint8_t { Clockwise, CounterClockwise };
// Godot's CompareOperator.
enum class CompareOp : std::uint8_t { Never, Less, Equal, LessOrEqual, Greater, NotEqual, GreaterOrEqual, Always };
// Godot's StencilOperation.
enum class StencilOp : std::uint8_t {
    Keep,
    Zero,
    Replace,
    IncrementAndClamp,
    DecrementAndClamp,
    Invert,
    IncrementAndWrap,
    DecrementAndWrap,
};
// Godot's LogicOperation.
enum class LogicOp : std::uint8_t {
    Clear,
    And,
    AndReverse,
    Copy,
    AndInverted,
    NoOp,
    Xor,
    Or,
    Nor,
    Equivalent,
    Invert,
    OrReverse,
    CopyInverted,
    OrInverted,
    Nand,
    Set,
};
// Godot's BlendFactor, in its order.
enum class BlendFactor : std::uint8_t {
    Zero,
    One,
    SrcColor,
    OneMinusSrcColor,
    DstColor,
    OneMinusDstColor,
    SrcAlpha,
    OneMinusSrcAlpha,
    DstAlpha,
    OneMinusDstAlpha,
    ConstantColor,
    OneMinusConstantColor,
    ConstantAlpha,
    OneMinusConstantAlpha,
    SrcAlphaSaturate,
    Src1Color,
    OneMinusSrc1Color,
    Src1Alpha,
    OneMinusSrc1Alpha,
};
// Godot's BlendOperation.
enum class BlendOp : std::uint8_t { Add, Subtract, ReverseSubtract, Min, Max };
// Godot's IndexBufferFormat and VertexFrequency.
enum class IndexFormat : std::uint8_t { Uint16, Uint32 };
enum class VertexFrequency : std::uint8_t { Vertex, Instance };

// How a sampler reads a texture (Godot's SamplerState enums, in its order).
enum class SamplerFilter : std::uint8_t { Nearest, Linear };
enum class SamplerRepeat : std::uint8_t { Repeat, MirroredRepeat, ClampToEdge, ClampToBorder, MirrorClampToEdge };
enum class SamplerBorderColor : std::uint8_t {
    FloatTransparentBlack,
    IntTransparentBlack,
    FloatOpaqueBlack,
    IntOpaqueBlack,
    FloatOpaqueWhite,
    IntOpaqueWhite,
};
inline constexpr std::size_t kSamplerBorderColorCount =
    static_cast<std::size_t>(SamplerBorderColor::IntOpaqueWhite) + 1;

// Godot's PipelineSpecializationConstantType and PipelineType.
enum class SpecializationConstantType : std::uint8_t { Bool, Int, Float };
enum class PipelineType : std::uint32_t { Rasterization, Compute, Raytracing };

// Godot's PipelineDynamicStateFlags: the states a pipeline leaves to the draw list.
enum class PipelineDynamicState : std::uint32_t {
    None = 0,
    LineWidth = 1u << 0,
    DepthBias = 1u << 1,
    BlendConstants = 1u << 2,
    DepthBounds = 1u << 3,
    StencilCompareMask = 1u << 4,
    StencilWriteMask = 1u << 5,
    StencilReference = 1u << 6,
};
RUNIC_RENDERER_FLAGS(PipelineDynamicState);

// Godot's ray tracing enums: what an acceleration structure is and how it is built.
enum class AccelerationStructureType : std::uint8_t { BottomLevel, TopLevel };
enum class AccelerationStructureFlags : std::uint32_t {
    None = 0,
    AllowUpdate = 1u << 0,
    AllowCompaction = 1u << 1,
    PreferFastTrace = 1u << 2,
    PreferFastBuild = 1u << 3,
    LowMemory = 1u << 4,
};
RUNIC_RENDERER_FLAGS(AccelerationStructureFlags);
enum class AccelerationStructureGeometryFlags : std::uint32_t {
    None = 0,
    Opaque = 1u << 0,
    NoDuplicateAnyHitInvocation = 1u << 1,
};
RUNIC_RENDERER_FLAGS(AccelerationStructureGeometryFlags);
enum class AccelerationStructureInstanceFlags : std::uint32_t {
    None = 0,
    TriangleFacingCullDisable = 1u << 0,
    TriangleFlipFacing = 1u << 1,
    ForceOpaque = 1u << 2,
    ForceNoOpaque = 1u << 3,
};
RUNIC_RENDERER_FLAGS(AccelerationStructureInstanceFlags);

// Godot's DriverResource: a native object of the driver, named without its API (0 where the API has
// none). Godot's deprecated Vulkan aliases are left out.
enum class DriverResource : std::uint8_t {
    LogicalDevice,
    PhysicalDevice,
    TopmostObject,
    CommandQueue,
    QueueFamily,
    Texture,
    TextureView,
    TextureDataFormat,
    Sampler,
    UniformSet,
    Buffer,
    ComputePipeline,
    RenderPipeline,
};

// Godot's Limit: what the device reports through LimitGet.
enum class Limit : std::uint8_t {
    MaxBoundUniformSets,
    MaxFramebufferColorAttachments,
    MaxTexturesPerUniformSet,
    MaxSamplersPerUniformSet,
    MaxStorageBuffersPerUniformSet,
    MaxStorageImagesPerUniformSet,
    MaxUniformBuffersPerUniformSet,
    MaxDrawIndexedIndex,
    MaxFramebufferHeight,
    MaxFramebufferWidth,
    MaxTextureArrayLayers,
    MaxTextureSize1D,
    MaxTextureSize2D,
    MaxTextureSize3D,
    MaxTextureSizeCube,
    MaxTexturesPerShaderStage,
    MaxSamplersPerShaderStage,
    MaxStorageBuffersPerShaderStage,
    MaxStorageImagesPerShaderStage,
    MaxUniformBuffersPerShaderStage,
    MaxPushConstantSize,
    MaxUniformBufferSize,
    MaxVertexInputAttributeOffset,
    MaxVertexInputAttributes,
    MaxVertexInputBindings,
    MaxVertexInputBindingStride,
    MinUniformBufferOffsetAlignment,
    MaxComputeSharedMemorySize,
    MaxComputeWorkgroupCountX,
    MaxComputeWorkgroupCountY,
    MaxComputeWorkgroupCountZ,
    MaxComputeWorkgroupInvocations,
    MaxComputeWorkgroupSizeX,
    MaxComputeWorkgroupSizeY,
    MaxComputeWorkgroupSizeZ,
    MaxViewportDimensionsX,
    MaxViewportDimensionsY,
    SubgroupSize,
    SubgroupMinSize,
    SubgroupMaxSize,
    SubgroupInShaders, // ShaderStages bits
    SubgroupOperations,
    MetalFxTemporalScalerMinScale = 46, // Godot's value, after its removed entries
    MetalFxTemporalScalerMaxScale,
    MaxShaderVaryings,
};

// Godot's Features: what the device may support (HasFeature).
enum class Feature : std::uint8_t {
    Multiview,
    HalfFloat,
    AttachmentVrs,
    MetalFxSpatial,
    MetalFxTemporal,
    // Without it, a fragment shader that only writes buffers (no attachment output) may be dropped by the
    // driver.
    FragmentShaderWithOnlySideEffects,
    BufferDeviceAddress,
    ImageAtomic32Bit,
    VulkanMemoryModel,
    FramebufferDepthResolve,
    PointSize,
    RayQuery,
    RaytracingPipeline,
    HdrOutput,
    RasterizationRateMap,
    GpuMappableBuffer,
};

// Godot's SubgroupOperations bits.
enum class SubgroupOperations : std::uint32_t {
    None = 0,
    Basic = 1u << 0,
    Vote = 1u << 1,
    Arithmetic = 1u << 2,
    Ballot = 1u << 3,
    Shuffle = 1u << 4,
    ShuffleRelative = 1u << 5,
    Clustered = 1u << 6,
    Quad = 1u << 7,
};
RUNIC_RENDERER_FLAGS(SubgroupOperations);

// Godot's DriverWorkarounds: what the device's higher code must do around a driver's bugs.
struct DriverWorkarounds {
    bool avoidComputeAfterDraw = false;
    bool dontPrintOnRenderPipelineCreationFailure = false;
    bool disableUbershaders = false;
    bool avoidStoreOpDontCareInDrawListWithNoBoundPipeline = false;
};

// An attachment index that names no attachment (Godot's ATTACHMENT_UNUSED).
inline constexpr std::int32_t kAttachmentUnused = -1;

// The planes a format may have at most (Godot's MAX_IMAGE_FORMAT_PLANES).
inline constexpr std::uint32_t kMaxImageFormatPlanes = 2;

// ---- textures, vertices and shaders, as the driver takes them --------------------------------------

// Godot's TextureFormat: what a texture is made from. usageBits holds TextureUsage bits and the driver's own.
struct TextureFormat {
    DataFormat format = DataFormat::R8Unorm;
    std::uint32_t width = 1;
    std::uint32_t height = 1;
    std::uint32_t depth = 1;
    std::uint32_t arrayLayers = 1;
    std::uint32_t mipmaps = 1;
    TextureType textureType = TextureType::Texture2D;
    TextureSamples samples = TextureSamples::Samples1;
    std::uint32_t usageBits = 0;
    std::vector<DataFormat> shareableFormats{};
    bool isResolveBuffer = false;
    bool isDiscardable = false;
    bool isSubsampled = false;

    // Godot's operator==, which leaves isSubsampled out.
    friend bool operator==(const TextureFormat &a, const TextureFormat &b) {
        return a.format == b.format && a.width == b.width && a.height == b.height && a.depth == b.depth &&
               a.arrayLayers == b.arrayLayers && a.mipmaps == b.mipmaps && a.textureType == b.textureType &&
               a.samples == b.samples && a.usageBits == b.usageBits && a.shareableFormats == b.shareableFormats &&
               a.isResolveBuffer == b.isResolveBuffer && a.isDiscardable == b.isDiscardable;
    }
};

// Godot's TextureView: the format and swizzle a texture is read with (Undefined: the texture's own format).
struct TextureView {
    DataFormat format = DataFormat::Undefined;
    TextureSwizzle swizzleR = TextureSwizzle::R;
    TextureSwizzle swizzleG = TextureSwizzle::G;
    TextureSwizzle swizzleB = TextureSwizzle::B;
    TextureSwizzle swizzleA = TextureSwizzle::A;
    friend bool operator==(const TextureView &, const TextureView &) = default;
};

// Godot's VertexAttributeBinding.
struct VertexAttributeBinding {
    std::uint32_t stride = 0;
    VertexFrequency frequency = VertexFrequency::Vertex;
};

// Godot's ShaderStageSPIRVData: one stage's SPIR-V, and the (set, binding) keys of its dynamic buffers.
struct ShaderStageSpirvData {
    ShaderStage shaderStage = ShaderStage::Vertex;
    std::vector<std::uint8_t> spirv;
    std::vector<std::uint64_t> dynamicBuffers;
};

// Godot's PipelineSpecializationConstant: a constant's type, its constant_id and its 32 bits (Godot's union of
// int_value, float_value and bool_value; IntValue reads them all).
inline constexpr std::uint32_t kNoConstantId = 0xffffffff;
struct PipelineSpecializationConstant {
    SpecializationConstantType type = SpecializationConstantType::Bool;
    std::uint32_t constantId = kNoConstantId;
    std::uint32_t intValue = 0;

    float FloatValue() const { return std::bit_cast<float>(intValue); }
    void SetFloatValue(float value) { intValue = std::bit_cast<std::uint32_t>(value); }
    bool BoolValue() const { return intValue != 0; }
    friend bool operator==(const PipelineSpecializationConstant &, const PipelineSpecializationConstant &) = default;
};

// Godot's ShaderUniform: one binding as a shader declares it. length: an array's elements, or a buffer's bytes.
// textureType and textureFormat are Undefined values (Godot's TEXTURE_TYPE_MAX, DATA_FORMAT_MAX) when not known.
inline constexpr TextureType kNoTextureType = static_cast<TextureType>(kTextureTypeCount);
inline constexpr UniformType kNoUniformType = static_cast<UniformType>(kUniformTypeCount);
struct ShaderUniform {
    UniformType type = kNoUniformType;
    bool writable = false;
    std::uint32_t binding = 0;
    ShaderStages stages = ShaderStages::None;
    std::uint32_t length = 0;
    TextureType textureType = kNoTextureType;
    DataFormat textureFormat = DataFormat::Undefined;

    friend bool operator==(const ShaderUniform &, const ShaderUniform &) = default;
    // Godot's operator<: by binding, then type, writability, stages, length, texture type and format.
    friend bool operator<(const ShaderUniform &a, const ShaderUniform &b) {
        if (a.binding != b.binding) {
            return a.binding < b.binding;
        }
        if (a.type != b.type) {
            return a.type < b.type;
        }
        if (a.writable != b.writable) {
            return a.writable < b.writable;
        }
        if (a.stages != b.stages) {
            return a.stages < b.stages;
        }
        if (a.length != b.length) {
            return a.length < b.length;
        }
        if (a.textureType != b.textureType) {
            return a.textureType < b.textureType;
        }
        if (a.textureFormat != b.textureFormat) {
            return a.textureFormat < b.textureFormat;
        }
        return false;
    }
};

// Godot's ShaderSpecializationConstant: a constant and the stages that declare it.
struct ShaderSpecializationConstant : PipelineSpecializationConstant {
    ShaderStages stages = ShaderStages::None;
    friend bool operator<(const ShaderSpecializationConstant &a, const ShaderSpecializationConstant &b) {
        return a.constantId < b.constantId;
    }
};

// Godot's ShaderReflection: what a shader's SPIR-V declares.
inline constexpr std::size_t kComputeAxes = 3;
struct ShaderReflection {
    std::uint64_t vertexInputMask = 0;
    std::uint32_t fragmentOutputMask = 0;
    PipelineType pipelineType = PipelineType::Rasterization;
    bool hasMultiview = false;
    bool hasPhysicalStorageBufferAddresses = false;
    bool hasDynamicBuffers = false;
    std::uint32_t computeLocalSize[kComputeAxes] = {};
    std::uint32_t pushConstantSize = 0;

    std::vector<std::vector<ShaderUniform>> uniformSets;
    std::vector<ShaderSpecializationConstant> specializationConstants;
    std::vector<ShaderStage> stagesVector;
    ShaderStages stagesBits = ShaderStages::None;
    ShaderStages pushConstantStages = ShaderStages::None;
};

// ---- format queries (rendering_device_commons.cpp) -------------------------------------------------

// Godot's FORMAT_NAMES, TEXTURE_TYPE_NAMES and SHADER_STAGE_NAMES ("Undefined" for no format; the ray tracing
// stages, which Godot's table leaves unnamed, are empty).
const char *FormatName(DataFormat format);
const char *TextureTypeName(TextureType type);
const char *ShaderStageName(ShaderStage stage);
// Godot's TEXTURE_SAMPLES_COUNT: the samples per pixel of each TextureSamples.
std::uint32_t TextureSamplesCount(TextureSamples samples);
// Godot's SAMPLER_BORDER_COLOR_VALUE: the color each border color reads as.
Math::Vec4 SamplerBorderColorValue(SamplerBorderColor color);

// Godot's get_image_format_pixel_size: bytes per pixel (per block row unit for compressed formats, which
// get_compressed_image_format_pixels_shifted then scales). An unhandled format reports itself and gives 1.
std::uint32_t FormatPixelSize(DataFormat format);
// Godot's get_compressed_image_format_block_dimensions: the block's width and height in pixels (1 x 1
// for an uncompressed format).
void FormatBlockDimensions(DataFormat format, std::uint32_t &width, std::uint32_t &height);
// Godot's get_compressed_image_format_block_byte_size: bytes per block (1 for an uncompressed format).
std::uint32_t FormatBlockByteSize(DataFormat format);
// Godot's get_compressed_image_format_pixels_shifted: the bytes of `pixels` pixel-size units of the format.
std::uint32_t FormatPixelsShifted(DataFormat format, std::uint32_t pixels);
// Godot's get_image_format_required_size: the bytes of `mipmaps` mipmaps from width x height x depth, and,
// when asked, the last mipmap's block-aligned width and height and its depth. 0 for no mipmap.
std::uint32_t ImageFormatRequiredSize(DataFormat format, std::uint32_t width, std::uint32_t height, std::uint32_t depth,
                                      std::uint32_t mipmaps, std::uint32_t *blockWidth = nullptr,
                                      std::uint32_t *blockHeight = nullptr, std::uint32_t *lastDepth = nullptr);
// Godot's get_image_required_mipmaps: the mipmaps down to 1 x 1 x 1.
std::uint32_t ImageRequiredMipmaps(std::uint32_t width, std::uint32_t height, std::uint32_t depth);
// Godot's format_has_depth, format_has_stencil and format_get_plane_count.
bool FormatHasDepth(DataFormat format);
bool FormatHasStencil(DataFormat format);
std::uint32_t FormatPlaneCount(DataFormat format);
// Godot's get_format_vertex_size: the bytes of one vertex attribute in the format; 0 when the format
// cannot be a vertex attribute.
std::uint32_t FormatVertexSize(DataFormat format);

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
    // Each layer's first mipmap, tightly packed (size.width * size.height * depth * FormatPixelSize);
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
    SamplerBorderColor borderColor = SamplerBorderColor::FloatOpaqueBlack;
    bool unnormalizedUvw = false;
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

// Godot's PipelineRasterizationState.
struct PipelineRasterizationState {
    bool enableDepthClamp = false;
    bool discardPrimitives = false;
    bool wireframe = false;
    CullMode cullMode = CullMode::None;
    FrontFace frontFace = FrontFace::Clockwise;
    bool depthBiasEnabled = false;
    float depthBiasConstantFactor = 0.0f;
    float depthBiasClamp = 0.0f;
    float depthBiasSlopeFactor = 0.0f;
    float lineWidth = 1.0f;
    std::uint32_t patchControlPoints = 1;
};

// Godot's PipelineMultisampleState.
struct PipelineMultisampleState {
    TextureSamples sampleCount = TextureSamples::Samples1;
    bool enableSampleShading = false;
    float minSampleShading = 0.0f;
    std::vector<std::uint32_t> sampleMask{};
    bool enableAlphaToCoverage = false;
    bool enableAlphaToOne = false;
};

// Godot's PipelineDepthStencilState.
struct PipelineDepthStencilState {
    // Godot's StencilOperationState.
    struct StencilOperationState {
        StencilOp fail = StencilOp::Zero;
        StencilOp pass = StencilOp::Zero;
        StencilOp depthFail = StencilOp::Zero;
        CompareOp compare = CompareOp::Always;
        std::uint32_t compareMask = 0;
        std::uint32_t writeMask = 0;
        std::uint32_t reference = 0;
    };

    bool enableDepthTest = false;
    bool enableDepthWrite = false;
    CompareOp depthCompareOperator = CompareOp::Always;
    bool enableDepthRange = false;
    float depthRangeMin = 0.0f;
    float depthRangeMax = 0.0f;
    bool enableStencil = false;
    StencilOperationState frontOp;
    StencilOperationState backOp;
};

// Godot's PipelineColorBlendState.
struct PipelineColorBlendState {
    // Godot's PipelineColorBlendState::Attachment.
    struct Attachment {
        bool enableBlend = false;
        BlendFactor srcColorBlendFactor = BlendFactor::Zero;
        BlendFactor dstColorBlendFactor = BlendFactor::Zero;
        BlendOp colorBlendOp = BlendOp::Add;
        BlendFactor srcAlphaBlendFactor = BlendFactor::Zero;
        BlendFactor dstAlphaBlendFactor = BlendFactor::Zero;
        BlendOp alphaBlendOp = BlendOp::Add;
        bool writeR = true;
        bool writeG = true;
        bool writeB = true;
        bool writeA = true;
    };

    // Godot's create_disabled and create_blend: `attachments` attachments, unblended or blended by alpha.
    static PipelineColorBlendState CreateDisabled(std::uint32_t attachmentCount = 1);
    static PipelineColorBlendState CreateBlend(std::uint32_t attachmentCount = 1);

    bool enableLogicOp = false;
    LogicOp logicOp = LogicOp::Clear;
    std::vector<Attachment> attachments{};            // one per render target texture
    Math::Vec4 blendConstant{0.0f, 0.0f, 0.0f, 1.0f}; // Godot's Color(): opaque black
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
