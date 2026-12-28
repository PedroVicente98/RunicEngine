#pragma once
/**************************************************************************/
/*  rendering_shader_container.h                                          */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_shader_container.h; rewritten in Runic types.

// A shader's stages and what they declare, in one block of bytes a driver reads (Godot's RenderingShaderContainer):
// the reflection SPIRV-Reflect reads from the SPIR-V, and each stage's code in the driver's own form (for Vulkan,
// SPIR-V encoded with smol-v and compressed with Zstandard; Drivers/Vulkan/VulkanShaderContainer.hpp). The bytes
// are Godot's layout: the fields keep Godot's 32-bit widths, so a container Godot writes reads here and back.

#include "RenderDeviceTypes.hpp"

#include "Result.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct SpvReflectShaderModule;
struct SpvReflectDescriptorBinding;
struct SpvReflectSpecializationConstant;

namespace Runic::Renderer::Detail {

// The key of a dynamic buffer in ShaderStageSpirvData::dynamicBuffers (Godot's ShaderRD::DynamicBuffer::encode).
inline constexpr std::uint32_t kDynamicBufferSetShift = 32;
constexpr std::uint64_t DynamicBufferKey(std::uint32_t setId, std::uint32_t binding) {
    return std::uint64_t(setId) << kDynamicBufferSetShift | std::uint64_t(binding);
}

class ShaderContainer {
  public:
    static constexpr std::uint32_t kContainerMagicNumber = 0x43535247;
    static constexpr std::uint32_t kContainerVersion = 2;

  protected:
    struct ContainerHeader {
        std::uint32_t magicNumber = 0;
        std::uint32_t version = 0;
        std::uint32_t format = 0;
        std::uint32_t formatVersion = 0;
        std::uint32_t shaderCount = 0;
    };

    struct ReflectionData {
        std::uint64_t vertexInputMask = 0;
        std::uint32_t fragmentOutputMask = 0;
        std::uint32_t specializationConstantsCount = 0;
        std::uint32_t pipelineType = static_cast<std::uint32_t>(PipelineType::Rasterization);
        std::uint32_t hasMultiview = 0;
        std::uint32_t hasPhysicalStorageBufferAddresses = 0;
        std::uint32_t hasDynamicBuffers = 0;
        std::uint32_t computeLocalSize[kComputeAxes] = {};
        std::uint32_t setCount = 0;
        std::uint32_t pushConstantSize = 0;
        std::uint32_t pushConstantStagesMask = 0;
        std::uint32_t stageCount = 0;
        std::uint32_t shaderNameLen = 0;
    };

    struct ReflectionBindingData {
        std::uint32_t type = 0;
        std::uint32_t binding = 0;
        std::uint32_t stages = 0;
        std::uint32_t length = 0; // an array's elements, or a buffer's bytes
        std::uint32_t writable = 0;
        std::uint32_t textureType = static_cast<std::uint32_t>(kNoTextureType);
        std::uint32_t textureFormat = static_cast<std::uint32_t>(DataFormat::Undefined);

        friend bool operator<(const ReflectionBindingData &a, const ReflectionBindingData &b) {
            return a.binding < b.binding;
        }
    };

    struct ReflectionSpecializationData {
        std::uint32_t type = 0;
        std::uint32_t constantId = 0;
        std::uint32_t intValue = 0;
        std::uint32_t stageFlags = 0;
    };

    struct ShaderHeader {
        std::uint32_t shaderStage = 0;
        std::uint32_t codeCompressedSize = 0;
        std::uint32_t codeCompressionFlags = 0;
        std::uint32_t codeDecompressedSize = 0;
    };

    ContainerHeader m_ContainerHeader;
    ReflectionData m_ReflectionData;
    std::vector<std::uint32_t> m_ReflectionBindingSetUniformsCount;
    std::vector<ReflectionBindingData> m_ReflectionBindingSetUniformsData;
    std::vector<ReflectionSpecializationData> m_ReflectionSpecializationData;
    std::vector<std::uint32_t> m_ReflectionShaderStages; // ShaderStage values, 32 bits each as in Godot's bytes

    virtual std::uint32_t Format() const = 0;
    virtual std::uint32_t FormatVersion() const = 0;

    // Called with a valid pointer.
    virtual std::uint32_t FromBytesHeaderExtraData(const std::uint8_t *bytes);
    virtual std::uint32_t FromBytesReflectionExtraData(const std::uint8_t *bytes);
    virtual std::uint32_t FromBytesReflectionBindingUniformExtraDataStart(const std::uint8_t *bytes);
    virtual std::uint32_t FromBytesReflectionBindingUniformExtraData(const std::uint8_t *bytes, std::uint32_t index);
    virtual std::uint32_t FromBytesReflectionSpecializationExtraDataStart(const std::uint8_t *bytes);
    virtual std::uint32_t FromBytesReflectionSpecializationExtraData(const std::uint8_t *bytes, std::uint32_t index);
    virtual std::uint32_t FromBytesShaderExtraDataStart(const std::uint8_t *bytes);
    virtual std::uint32_t FromBytesShaderExtraData(const std::uint8_t *bytes, std::uint32_t index);
    virtual std::uint32_t FromBytesFooterExtraData(const std::uint8_t *bytes);

    // Called with nullptr to get the size of the data.
    virtual std::uint32_t ToBytesHeaderExtraData(std::uint8_t *bytes) const;
    virtual std::uint32_t ToBytesReflectionExtraData(std::uint8_t *bytes) const;
    virtual std::uint32_t ToBytesReflectionBindingUniformExtraData(std::uint8_t *bytes, std::uint32_t index) const;
    virtual std::uint32_t ToBytesReflectionSpecializationExtraData(std::uint8_t *bytes, std::uint32_t index) const;
    virtual std::uint32_t ToBytesShaderExtraData(std::uint8_t *bytes, std::uint32_t index) const;
    virtual std::uint32_t ToBytesFooterExtraData(std::uint8_t *bytes) const;

    // A symbol of up to two stages and SPIRV-Reflect's record of it in each (Godot's ReflectSymbol).
    template <class T> struct ReflectSymbol {
        static constexpr std::size_t kStageSlots = 2;
        // Godot's STAGE_INDEX: vertex and the control stage use slot 0, fragment and evaluation slot 1, compute 0;
        // the ray tracing stages are 0 (Godot's table lists only the first five).
        static constexpr std::array<std::uint32_t, kShaderStageCount> kStageIndex = {0, 1, 0, 1, 0};

        ShaderStages stages = ShaderStages::None;

      private:
        const T *m_SpvReflect[kStageSlots] = {nullptr};

      public:
        constexpr std::uint32_t GetIndexForStage(ShaderStage stage) const {
            return kStageIndex[static_cast<std::size_t>(stage)];
        }
        const T &GetSpvReflect(ShaderStage stage) const;
        // The first stage's record (when several stages are set); a symbol without stages is a bug.
        const T &GetSpvReflect() const;
        void SetSpvReflect(ShaderStage stage, const T *spv);
    };

    struct ReflectUniform : ReflectSymbol<SpvReflectDescriptorBinding> {
        UniformType type = kNoUniformType;
        std::uint32_t binding = 0;
        std::uint32_t length = 0; // an array's elements, or a buffer's bytes
        bool writable = false;
        TextureType textureType = kNoTextureType;
        DataFormat textureFormat = DataFormat::Undefined;

        friend bool operator<(const ReflectUniform &a, const ReflectUniform &b) {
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
            return false;
        }
    };

    struct ReflectSpecializationConstant : ReflectSymbol<SpvReflectSpecializationConstant> {
        SpecializationConstantType type = SpecializationConstantType::Bool;
        std::uint32_t constantId = kNoConstantId;
        std::uint32_t intValue = 0; // Godot's union of int_value, float_value and bool_value

        friend bool operator<(const ReflectSpecializationConstant &a, const ReflectSpecializationConstant &b) {
            return a.constantId < b.constantId;
        }
    };

    // One stage's SPIR-V and SPIRV-Reflect's module of it.
    class ReflectShaderStage {
        friend class ShaderContainer;

        std::vector<std::uint8_t> m_SpirvData;
        std::unique_ptr<SpvReflectShaderModule> m_Module;

      public:
        ShaderStage shaderStage = ShaderStage::Vertex;
        const SpvReflectShaderModule &Module() const;
        std::span<const std::uint32_t> Spirv() const;
        const std::vector<std::uint8_t> &SpirvData() const { return m_SpirvData; }

        ReflectShaderStage();
        ReflectShaderStage(ReflectShaderStage &&) noexcept;
        ReflectShaderStage &operator=(ReflectShaderStage &&) noexcept;
        ~ReflectShaderStage();
    };

    using ReflectDescriptorSet = std::vector<ReflectUniform>;

    struct ReflectShader {
        std::uint64_t vertexInputMask = 0;
        std::uint32_t fragmentOutputMask = 0;
        std::uint32_t computeLocalSize[kComputeAxes] = {};
        std::uint32_t pushConstantSize = 0;
        bool hasMultiview = false;
        bool hasPhysicalStorageBufferAddresses = false;
        bool hasDynamicBuffers = false;
        PipelineType pipelineType = PipelineType::Rasterization;

        std::vector<ReflectShaderStage> shaderStages;
        std::vector<ReflectDescriptorSet> uniformSets;
        std::vector<ReflectSymbol<SpvReflectDescriptorBinding>> reflectUniforms;
        std::vector<ReflectSpecializationConstant> specializationConstants;
        std::vector<ReflectSymbol<SpvReflectSpecializationConstant>> reflectSpecializationConstants;
        std::vector<ShaderStage> stagesVector;
        ShaderStages stagesBits = ShaderStages::None;
        ShaderStages pushConstantStages = ShaderStages::None;

        bool IsCompute() const { return HasAll(stagesBits, StageBit(ShaderStage::Compute)); }

        // The uniform at a flat index over every set.
        ReflectUniform &UniformAt(std::uint32_t index);
        std::uint32_t UniformCount() const;
    };

    // Called when SetFromShaderReflection is done, so a driver's container can update its own records.
    virtual void SetFromShaderReflectionPost(const ReflectShader &shader);

    // Called by SetCodeFromSpirv: the stages' code in the driver's form.
    virtual bool SetCodeFromSpirvStages(const ReflectShader &shader) = 0;

    void SetFromShaderReflection(const ReflectShader &reflection);
    Core::Result<void> ReflectSpirv(std::string_view shaderName, std::span<const ShaderStageSpirvData> spirv,
                                    ReflectShader &shader);

  public:
    enum CompressionFlags : std::uint32_t {
        kCompressionFlagZstd = 0x1,
    };

    struct Shader {
        ShaderStage shaderStage = ShaderStage::Vertex;
        std::vector<std::uint8_t> codeCompressedBytes;
        std::uint32_t codeCompressionFlags = 0;
        std::uint32_t codeDecompressedSize = 0;
    };

    std::string shaderName;
    std::vector<Shader> shaders;

    bool SetCodeFromSpirv(std::string_view shaderName, std::span<const ShaderStageSpirvData> spirv);
    ShaderReflection GetShaderReflection() const;
    bool FromBytes(std::span<const std::uint8_t> bytes);
    std::vector<std::uint8_t> ToBytes() const;
    bool CompressCode(const std::uint8_t *decompressedBytes, std::uint32_t decompressedSize,
                      std::uint8_t *compressedBytes, std::uint32_t *compressedSize,
                      std::uint32_t *compressedFlags) const;
    bool DecompressCode(const std::uint8_t *compressedBytes, std::uint32_t compressedSize,
                        std::uint32_t compressedFlags, std::uint8_t *decompressedBytes,
                        std::uint32_t decompressedSize) const;
    ShaderContainer();
    virtual ~ShaderContainer();
};

// The kind of container a driver reads, and the shader language it takes (Godot's RenderingShaderContainerFormat).
class ShaderContainerFormat {
  public:
    virtual ~ShaderContainerFormat() = default;
    virtual std::unique_ptr<ShaderContainer> CreateContainer() const = 0;
    virtual ShaderLanguageVersion GetShaderLanguageVersion() const = 0;
    virtual ShaderSpirvVersion GetShaderSpirvVersion(ShaderStage stage) const = 0;
};

} // namespace Runic::Renderer::Detail
