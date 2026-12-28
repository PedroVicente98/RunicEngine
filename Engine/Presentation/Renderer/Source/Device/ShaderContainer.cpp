/**************************************************************************/
/*  rendering_shader_container.cpp                                        */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/rendering_shader_container.cpp; rewritten in Runic types.

#include "Device/ShaderContainer.hpp"

#include "Assert.hpp"
#include "Log.hpp"

#include <spirv_reflect.h>
#include <zstd.h>

#include <algorithm>
#include <cstring>
#include <format>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::uint64_t kAlignment = sizeof(std::uint32_t);
// Godot's Compression::zstd_level default (compression/formats/zstd/compression_level).
constexpr int kZstdLevel = 3;
// The size of a specialization constant's default value Godot reads (4 bytes).
constexpr std::uint32_t kSpecializationValueBytes = 4;
constexpr std::uint32_t kNotWritable = SPV_REFLECT_DECORATION_NON_WRITABLE;
constexpr std::uint64_t kOneLocation = 1;
constexpr std::uint32_t kOneElement = 1;
constexpr std::uint32_t kNoLength = 0;

std::uint64_t AlignedTo(std::uint64_t size, std::uint64_t alignment) {
    if (size % alignment) {
        return size + (alignment - (size % alignment));
    } else {
        return size;
    }
}

std::string_view StageName(ShaderStage stage) { return ShaderStageName(stage); }

TextureType SpvImageDimToTextureType(SpvDim dim, bool arrayed) {
    switch (dim) {
    case SpvDim1D:
        return arrayed ? TextureType::Texture1DArray : TextureType::Texture1D;
    case SpvDim2D:
        return arrayed ? TextureType::Texture2DArray : TextureType::Texture2D;
    case SpvDim3D:
        return TextureType::Texture3D;
    case SpvDimCube:
        return arrayed ? TextureType::TextureCubeArray : TextureType::TextureCube;
    default:
        return kNoTextureType;
    }
}

DataFormat SpvImageFormatToDataFormat(const SpvImageFormat format) {
    switch (format) {
    case SpvImageFormatUnknown:
        return DataFormat::Undefined;
    case SpvImageFormatRgba32f:
        return DataFormat::R32G32B32A32Sfloat;
    case SpvImageFormatRgba16f:
        return DataFormat::R16G16B16A16Sfloat;
    case SpvImageFormatR32f:
        return DataFormat::R32Sfloat;
    case SpvImageFormatRgba8:
        return DataFormat::R8G8B8A8Unorm;
    case SpvImageFormatRgba8Snorm:
        return DataFormat::R8G8B8A8Snorm;
    case SpvImageFormatRg32f:
        return DataFormat::R32G32Sfloat;
    case SpvImageFormatRg16f:
        return DataFormat::R16G16Sfloat;
    case SpvImageFormatR11fG11fB10f:
        return DataFormat::B10G11R11UfloatPack32;
    case SpvImageFormatR16f:
        return DataFormat::R16Sfloat;
    case SpvImageFormatRgba16:
        return DataFormat::R16G16B16A16Unorm;
    case SpvImageFormatRgb10A2:
        return DataFormat::A2B10G10R10UnormPack32;
    case SpvImageFormatRg16:
        return DataFormat::R16G16Unorm;
    case SpvImageFormatRg8:
        return DataFormat::R8G8Unorm;
    case SpvImageFormatR16:
        return DataFormat::R16Unorm;
    case SpvImageFormatR8:
        return DataFormat::R8Unorm;
    case SpvImageFormatRgba16Snorm:
        return DataFormat::R16G16B16A16Snorm;
    case SpvImageFormatRg16Snorm:
        return DataFormat::R16G16Snorm;
    case SpvImageFormatRg8Snorm:
        return DataFormat::R8G8Snorm;
    case SpvImageFormatR16Snorm:
        return DataFormat::R16Snorm;
    case SpvImageFormatR8Snorm:
        return DataFormat::R8Snorm;
    case SpvImageFormatRgba32i:
        return DataFormat::R32G32B32A32Sint;
    case SpvImageFormatRgba16i:
        return DataFormat::R16G16B16A16Sint;
    case SpvImageFormatRgba8i:
        return DataFormat::R8G8B8A8Sint;
    case SpvImageFormatR32i:
        return DataFormat::R32Sint;
    case SpvImageFormatRg32i:
        return DataFormat::R32G32Sint;
    case SpvImageFormatRg16i:
        return DataFormat::R16G16Sint;
    case SpvImageFormatRg8i:
        return DataFormat::R8G8Sint;
    case SpvImageFormatR16i:
        return DataFormat::R16Sint;
    case SpvImageFormatR8i:
        return DataFormat::R8Sint;
    case SpvImageFormatRgba32ui:
        return DataFormat::R32G32B32A32Uint;
    case SpvImageFormatRgba16ui:
        return DataFormat::R16G16B16A16Uint;
    case SpvImageFormatRgba8ui:
        return DataFormat::R8G8B8A8Uint;
    case SpvImageFormatR32ui:
        return DataFormat::R32Uint;
    case SpvImageFormatRgb10a2ui:
        return DataFormat::A2B10G10R10UintPack32;
    case SpvImageFormatRg32ui:
        return DataFormat::R32G32Uint;
    case SpvImageFormatRg16ui:
        return DataFormat::R16G16Uint;
    case SpvImageFormatRg8ui:
        return DataFormat::R8G8Uint;
    case SpvImageFormatR16ui:
        return DataFormat::R16Uint;
    case SpvImageFormatR8ui:
        return DataFormat::R8Uint;
    case SpvImageFormatR64ui:
        return DataFormat::R64Uint;
    case SpvImageFormatR64i:
        return DataFormat::R64Sint;
    case SpvImageFormatMax:
        return DataFormat::Undefined;
    }
    return DataFormat::Undefined;
}

// Godot's ERR_FAIL_COND_V_MSG for the bool members: report and return false.
bool Failed(std::string_view message) {
    RUNIC_LOG_ERROR("RUNIC: renderer: {}", message);
    return false;
}

} // namespace

template <class T> const T &ShaderContainer::ReflectSymbol<T>::GetSpvReflect(ShaderStage stage) const {
    const T *info = m_SpvReflect[GetIndexForStage(stage)];
    RUNIC_ASSERT(info != nullptr); // the caller names a valid stage
    return *info;
}

template <class T> const T &ShaderContainer::ReflectSymbol<T>::GetSpvReflect() const {
    for (const T *d : m_SpvReflect) {
        if (d != nullptr) {
            return *d;
        }
    }
    RUNIC_ASSERT(false && "No stages set in ReflectSymbol");
    return *m_SpvReflect[0];
}

template <class T> void ShaderContainer::ReflectSymbol<T>::SetSpvReflect(ShaderStage stage, const T *spv) {
    stages = stages | StageBit(stage);
    m_SpvReflect[GetIndexForStage(stage)] = spv;
}

ShaderContainer::ReflectShaderStage::ReflectShaderStage() : m_Module(std::make_unique<SpvReflectShaderModule>()) {
    std::memset(m_Module.get(), 0, sizeof(SpvReflectShaderModule));
}

ShaderContainer::ReflectShaderStage::ReflectShaderStage(ReflectShaderStage &&) noexcept = default;
ShaderContainer::ReflectShaderStage &
ShaderContainer::ReflectShaderStage::operator=(ReflectShaderStage &&) noexcept = default;

ShaderContainer::ReflectShaderStage::~ReflectShaderStage() {
    if (m_Module) {
        spvReflectDestroyShaderModule(m_Module.get());
    }
}

const SpvReflectShaderModule &ShaderContainer::ReflectShaderStage::Module() const { return *m_Module; }

std::span<const std::uint32_t> ShaderContainer::ReflectShaderStage::Spirv() const {
    return {reinterpret_cast<const std::uint32_t *>(m_SpirvData.data()), m_SpirvData.size() / sizeof(std::uint32_t)};
}

ShaderContainer::ReflectUniform &ShaderContainer::ReflectShader::UniformAt(std::uint32_t index) {
    const std::uint32_t total = UniformCount();
    for (ReflectDescriptorSet &set : uniformSets) {
        if (index < set.size()) {
            return set[index];
        }
        index -= static_cast<std::uint32_t>(set.size());
    }
    RUNIC_LOG_ERROR("RUNIC: renderer: uniform index {} out of range (total {})", index, total);
    RUNIC_ASSERT(false && "uniform index out of range");
    return uniformSets.front().front();
}

std::uint32_t ShaderContainer::ReflectShader::UniformCount() const {
    std::uint32_t count = 0;
    for (const ReflectDescriptorSet &set : uniformSets) {
        count += static_cast<std::uint32_t>(set.size());
    }
    return count;
}

std::uint32_t ShaderContainer::FromBytesHeaderExtraData(const std::uint8_t *) { return 0; }
std::uint32_t ShaderContainer::FromBytesReflectionExtraData(const std::uint8_t *) { return 0; }
std::uint32_t ShaderContainer::FromBytesReflectionBindingUniformExtraDataStart(const std::uint8_t *) { return 0; }
std::uint32_t ShaderContainer::FromBytesReflectionBindingUniformExtraData(const std::uint8_t *, std::uint32_t) {
    return 0;
}
std::uint32_t ShaderContainer::FromBytesReflectionSpecializationExtraDataStart(const std::uint8_t *) { return 0; }
std::uint32_t ShaderContainer::FromBytesReflectionSpecializationExtraData(const std::uint8_t *, std::uint32_t) {
    return 0;
}
std::uint32_t ShaderContainer::FromBytesShaderExtraDataStart(const std::uint8_t *) { return 0; }
std::uint32_t ShaderContainer::FromBytesShaderExtraData(const std::uint8_t *, std::uint32_t) { return 0; }
std::uint32_t ShaderContainer::FromBytesFooterExtraData(const std::uint8_t *) { return 0; }
std::uint32_t ShaderContainer::ToBytesHeaderExtraData(std::uint8_t *) const { return 0; }
std::uint32_t ShaderContainer::ToBytesReflectionExtraData(std::uint8_t *) const { return 0; }
std::uint32_t ShaderContainer::ToBytesReflectionBindingUniformExtraData(std::uint8_t *, std::uint32_t) const {
    return 0;
}
std::uint32_t ShaderContainer::ToBytesReflectionSpecializationExtraData(std::uint8_t *, std::uint32_t) const {
    return 0;
}
std::uint32_t ShaderContainer::ToBytesShaderExtraData(std::uint8_t *, std::uint32_t) const { return 0; }
std::uint32_t ShaderContainer::ToBytesFooterExtraData(std::uint8_t *) const { return 0; }

void ShaderContainer::SetFromShaderReflectionPost(const ReflectShader &) {
    // Do nothing.
}

Core::Result<void> ShaderContainer::ReflectSpirv(std::string_view name, std::span<const ShaderStageSpirvData> spirv,
                                                 ReflectShader &shader) {
    ReflectShader &reflection = shader;

    shaderName = std::string(name);

    const auto spirvSize = static_cast<std::uint32_t>(spirv.size());

    std::vector<ReflectShaderStage> &refl = shader.shaderStages;
    refl.resize(spirvSize);

    bool pipelineTypeDetected = false;
    for (std::uint32_t i = 0; i < spirvSize; i++) {
        const ShaderStage stage = spirv[i].shaderStage;
        const ShaderStages stageFlag = StageBit(stage);
        refl[i].shaderStage = stage;
        refl[i].m_SpirvData = spirv[i].spirv;

        PipelineType pipelineType = {};
        switch (stage) {
        case ShaderStage::Vertex:
        case ShaderStage::Fragment:
        case ShaderStage::TesselationControl:
        case ShaderStage::TesselationEvaluation:
            pipelineType = PipelineType::Rasterization;
            break;
        case ShaderStage::Compute:
            pipelineType = PipelineType::Compute;
            break;
        case ShaderStage::Raygen:
        case ShaderStage::AnyHit:
        case ShaderStage::ClosestHit:
        case ShaderStage::Miss:
        case ShaderStage::Intersection:
            pipelineType = PipelineType::Raytracing;
            break;
        }

        if (pipelineTypeDetected) {
            if (shader.pipelineType != pipelineType) {
                return Core::Fail("Shader stages of different pipeline types cannot be mixed in the same shader "
                                  "container.");
            }
        } else {
            shader.pipelineType = pipelineType;
            pipelineTypeDetected = true;
        }

        const std::vector<std::uint64_t> &dynamicBuffers = spirv[i].dynamicBuffers;

        if (stage == ShaderStage::Compute && spirvSize != 1) {
            return Core::Fail("Compute shaders can only receive one stage, dedicated to compute.");
        }
        if (HasAll(reflection.stagesBits, stageFlag)) {
            return Core::Fail(std::format("Stage {} submitted more than once.", StageName(stage)));
        }
        reflection.stagesBits = reflection.stagesBits | stageFlag;

        // Every ray tracing stage sees the uniforms, which keeps ray tracing pipelines simple (only Vulkan cares).
        ShaderStages uniformStageFlags;
        if (pipelineType == PipelineType::Raytracing) {
            uniformStageFlags = ShaderStages::Raygen | ShaderStages::AnyHit | ShaderStages::ClosestHit |
                                ShaderStages::Miss | ShaderStages::Intersection;
        } else {
            uniformStageFlags = stageFlag;
        }

        {
            SpvReflectShaderModule &module = *refl[i].m_Module;
            const std::uint8_t *code = spirv[i].spirv.data();
            SpvReflectResult result =
                spvReflectCreateShaderModule2(SPV_REFLECT_MODULE_FLAG_NO_COPY, spirv[i].spirv.size(), code, &module);
            if (result != SPV_REFLECT_RESULT_SUCCESS) {
                return Core::Fail(
                    std::format("Reflection of SPIR-V shader stage '{}' failed parsing shader.", StageName(stage)));
            }

            for (std::uint32_t j = 0; j < module.capability_count; j++) {
                switch (module.capabilities[j].value) {
                case SpvCapabilityMultiView: {
                    reflection.hasMultiview = true;
                } break;
                case SpvCapabilityPhysicalStorageBufferAddresses: {
                    reflection.hasPhysicalStorageBufferAddresses = true;
                } break;
                default: {
                }
                }
            }

            if (reflection.IsCompute()) {
                reflection.computeLocalSize[0] = module.entry_points->local_size.x;
                reflection.computeLocalSize[1] = module.entry_points->local_size.y;
                reflection.computeLocalSize[2] = module.entry_points->local_size.z;
            }
            std::uint32_t bindingCount = 0;
            result = spvReflectEnumerateDescriptorBindings(&module, &bindingCount, nullptr);
            if (result != SPV_REFLECT_RESULT_SUCCESS) {
                return Core::Fail(
                    std::format("Reflection of SPIR-V shader stage '{}' failed enumerating descriptor bindings.",
                                StageName(stage)));
            }

            if (bindingCount > 0) {
                // Parse bindings.
                std::vector<SpvReflectDescriptorBinding *> bindings(bindingCount);
                result = spvReflectEnumerateDescriptorBindings(&module, &bindingCount, bindings.data());
                if (result != SPV_REFLECT_RESULT_SUCCESS) {
                    return Core::Fail(
                        std::format("Reflection of SPIR-V shader stage '{}' failed getting descriptor bindings.",
                                    StageName(stage)));
                }

                for (std::uint32_t j = 0; j < bindingCount; j++) {
                    const SpvReflectDescriptorBinding &binding = *bindings[j];

                    ReflectUniform uniform;
                    uniform.SetSpvReflect(stage, &binding);

                    bool needArrayDimensions = false;
                    bool needBlockSize = false;
                    bool mayBeWritable = false;
                    bool isImage = false;

                    switch (binding.descriptor_type) {
                    case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER: {
                        uniform.type = UniformType::Sampler;
                        needArrayDimensions = true;
                    } break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER: {
                        uniform.type = UniformType::SamplerWithTexture;
                        needArrayDimensions = true;
                        isImage = true;
                    } break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE: {
                        uniform.type = UniformType::Texture;
                        needArrayDimensions = true;
                        isImage = true;
                    } break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_IMAGE: {
                        uniform.type = UniformType::StorageImage;
                        needArrayDimensions = true;
                        mayBeWritable = true;
                        isImage = true;
                    } break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER: {
                        uniform.type = UniformType::TextureBuffer;
                        needArrayDimensions = true;
                        isImage = true;
                    } break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER: {
                        uniform.type = UniformType::ImageBuffer;
                        needArrayDimensions = true;
                        mayBeWritable = true;
                        isImage = true;
                    } break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER: {
                        const std::uint64_t key = DynamicBufferKey(binding.set, binding.binding);
                        if (std::find(dynamicBuffers.begin(), dynamicBuffers.end(), key) != dynamicBuffers.end()) {
                            uniform.type = UniformType::UniformBufferDynamic;
                            reflection.hasDynamicBuffers = true;
                        } else {
                            uniform.type = UniformType::UniformBuffer;
                        }
                        needBlockSize = true;
                    } break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER: {
                        const std::uint64_t key = DynamicBufferKey(binding.set, binding.binding);
                        if (std::find(dynamicBuffers.begin(), dynamicBuffers.end(), key) != dynamicBuffers.end()) {
                            uniform.type = UniformType::StorageBufferDynamic;
                            reflection.hasDynamicBuffers = true;
                        } else {
                            uniform.type = UniformType::StorageBuffer;
                        }
                        needBlockSize = true;
                        mayBeWritable = true;
                    } break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC: {
                        RUNIC_LOG_ERROR("RUNIC: renderer: Dynamic uniform buffer not supported.");
                        continue;
                    } break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC: {
                        RUNIC_LOG_ERROR("RUNIC: renderer: Dynamic storage buffer not supported.");
                        continue;
                    } break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_INPUT_ATTACHMENT: {
                        uniform.type = UniformType::InputAttachment;
                        needArrayDimensions = true;
                        isImage = true;
                    } break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR: {
                        uniform.type = UniformType::AccelerationStructure;
                    } break;
                    }

                    if (needArrayDimensions) {
                        uniform.length = kOneElement;
                        for (std::uint32_t k = 0; k < binding.array.dims_count; k++) {
                            uniform.length *= binding.array.dims[k];
                        }
                    } else if (needBlockSize) {
                        uniform.length = binding.block.size;
                    } else {
                        uniform.length = kNoLength;
                    }

                    if (mayBeWritable) {
                        if (binding.descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_IMAGE) {
                            uniform.writable = !(binding.decoration_flags & kNotWritable);
                        } else {
                            uniform.writable = !(binding.decoration_flags & kNotWritable) &&
                                               !(binding.block.decoration_flags & kNotWritable);
                        }
                    } else {
                        uniform.writable = false;
                    }

                    // The texture type and format, checked when uniform sets are made. Input attachments do not
                    // say whether they are 2D or 2D arrays (multiview), so they are not checked.
                    if (isImage && binding.descriptor_type != SPV_REFLECT_DESCRIPTOR_TYPE_INPUT_ATTACHMENT) {
                        uniform.textureType = SpvImageDimToTextureType(binding.image.dim, binding.image.arrayed);
                        uniform.textureFormat = SpvImageFormatToDataFormat(binding.image.image_format);

                        if (uniform.textureType == kNoTextureType) {
                            return Core::Fail(
                                std::format("On shader stage '{}', uniform '{}' does not have a valid texture type.",
                                            StageName(stage), binding.name));
                        }
                    }

                    uniform.binding = binding.binding;
                    const std::uint32_t set = binding.set;

                    if (set >= kMaxUniformSets) {
                        return Core::Fail(std::format("On shader stage '{}', uniform '{}' uses a set ({}) index "
                                                      "larger than what is supported ({}).",
                                                      StageName(stage), binding.name, set, kMaxUniformSets));
                    }

                    if (set < reflection.uniformSets.size()) {
                        // Check if this already exists.
                        bool exists = false;
                        for (ReflectUniform &existing : reflection.uniformSets[set]) {
                            if (existing.binding == uniform.binding) {
                                // Already exists: the same type, size and writability.
                                if (existing.type != uniform.type) {
                                    return Core::Fail(std::format(
                                        "On shader stage '{}', uniform '{}' trying to reuse location for set={}, "
                                        "binding={} with different uniform type.",
                                        StageName(stage), binding.name, set, uniform.binding));
                                }
                                if (existing.length != uniform.length) {
                                    return Core::Fail(std::format(
                                        "On shader stage '{}', uniform '{}' trying to reuse location for set={}, "
                                        "binding={} with different uniform size.",
                                        StageName(stage), binding.name, set, uniform.binding));
                                }
                                if (existing.writable != uniform.writable) {
                                    return Core::Fail(std::format(
                                        "On shader stage '{}', uniform '{}' trying to reuse location for set={}, "
                                        "binding={} with different writability.",
                                        StageName(stage), binding.name, set, uniform.binding));
                                }

                                // Just append stage mask and return.
                                existing.stages = existing.stages | uniformStageFlags;
                                exists = true;
                                break;
                            }
                        }

                        if (exists) {
                            continue; // Merged.
                        }
                    }

                    uniform.stages = uniform.stages | uniformStageFlags;

                    if (set >= reflection.uniformSets.size()) {
                        reflection.uniformSets.resize(set + 1);
                    }

                    reflection.uniformSets[set].push_back(uniform);
                }
            }

            {
                // Specialization constants.
                std::uint32_t scCount = 0;
                result = spvReflectEnumerateSpecializationConstants(&module, &scCount, nullptr);
                if (result != SPV_REFLECT_RESULT_SUCCESS) {
                    return Core::Fail(std::format(
                        "Reflection of SPIR-V shader stage '{}' failed enumerating specialization constants.",
                        StageName(stage)));
                }

                if (scCount) {
                    std::vector<SpvReflectSpecializationConstant *> specConstants(scCount);
                    result = spvReflectEnumerateSpecializationConstants(&module, &scCount, specConstants.data());
                    if (result != SPV_REFLECT_RESULT_SUCCESS) {
                        return Core::Fail(std::format(
                            "Reflection of SPIR-V shader stage '{}' failed obtaining specialization constants.",
                            StageName(stage)));
                    }

                    for (std::uint32_t j = 0; j < scCount; j++) {
                        std::int32_t existing = -1;
                        ReflectSpecializationConstant sconst;
                        SpvReflectSpecializationConstant *spc = specConstants[j];
                        sconst.SetSpvReflect(stage, spc);

                        if (spc->default_value_size != kSpecializationValueBytes) {
                            return Core::Fail(std::format(
                                "Reflection of SPIR-V shader stage '{}' failed because the specialization constant "
                                "#{}'s default value is not 4 bytes long ({}) and is currently not supported.",
                                StageName(stage), spc->constant_id, spc->default_value_size));
                        }

                        sconst.constantId = spc->constant_id;
                        sconst.intValue = 0; // Clear previous value JIC.

                        std::uint32_t defaultBits = 0;
                        std::memcpy(&defaultBits, spc->default_value, sizeof(defaultBits));
                        switch (spc->type_description->op) {
                        case SpvOpTypeBool:
                            sconst.type = SpecializationConstantType::Bool;
                            sconst.intValue = defaultBits != 0; // Godot's bool_value
                            break;
                        case SpvOpTypeInt:
                            sconst.type = SpecializationConstantType::Int;
                            sconst.intValue = defaultBits;
                            break;
                        case SpvOpTypeFloat:
                            sconst.type = SpecializationConstantType::Float;
                            sconst.intValue = defaultBits; // Godot's float_value, its bits
                            break;
                        default:
                            return Core::Fail(std::format(
                                "Reflection of SPIR-V shader stage '{}' failed because the specialization constant "
                                "#{} does not use a known operation ({}).",
                                StageName(stage), spc->constant_id, static_cast<int>(spc->type_description->op)));
                        }

                        sconst.stages = sconst.stages | stageFlag;

                        for (std::uint32_t k = 0; k < reflection.specializationConstants.size(); k++) {
                            if (reflection.specializationConstants[k].constantId == sconst.constantId) {
                                if (reflection.specializationConstants[k].type != sconst.type) {
                                    return Core::Fail(std::format("More than one specialization constant used for "
                                                                  "id ({}), but their types differ.",
                                                                  sconst.constantId));
                                }
                                if (reflection.specializationConstants[k].intValue != sconst.intValue) {
                                    return Core::Fail(std::format("More than one specialization constant used for "
                                                                  "id ({}), but their default values differ.",
                                                                  sconst.constantId));
                                }
                                existing = static_cast<std::int32_t>(k);
                                break;
                            }
                        }

                        if (existing >= 0) {
                            ReflectSpecializationConstant &found = reflection.specializationConstants[existing];
                            found.stages = found.stages | stageFlag;
                        } else {
                            reflection.specializationConstants.push_back(sconst);
                        }
                    }

                    std::sort(reflection.specializationConstants.begin(), reflection.specializationConstants.end());
                }
            }

            if (stage == ShaderStage::Vertex || stage == ShaderStage::Fragment) {
                std::uint32_t ivCount = 0;
                result = spvReflectEnumerateInputVariables(&module, &ivCount, nullptr);
                if (result != SPV_REFLECT_RESULT_SUCCESS) {
                    return Core::Fail(
                        std::format("Reflection of SPIR-V shader stage '{}' failed enumerating input variables.",
                                    StageName(stage)));
                }

                if (ivCount) {
                    std::vector<SpvReflectInterfaceVariable *> inputVars(ivCount);
                    result = spvReflectEnumerateInputVariables(&module, &ivCount, inputVars.data());
                    if (result != SPV_REFLECT_RESULT_SUCCESS) {
                        return Core::Fail(
                            std::format("Reflection of SPIR-V shader stage '{}' failed obtaining input variables.",
                                        StageName(stage)));
                    }

                    for (const SpvReflectInterfaceVariable *v : inputVars) {
                        if (!v) {
                            continue;
                        }
                        if (stage == ShaderStage::Vertex) {
                            if (v->decoration_flags == 0) { // Regular input.
                                reflection.vertexInputMask |= (kOneLocation << v->location);
                            }
                        }
                        if (v->built_in == SpvBuiltInViewIndex) {
                            reflection.hasMultiview = true;
                        }
                    }
                }
            }

            if (stage == ShaderStage::Fragment) {
                std::uint32_t ovCount = 0;
                result = spvReflectEnumerateOutputVariables(&module, &ovCount, nullptr);
                if (result != SPV_REFLECT_RESULT_SUCCESS) {
                    return Core::Fail(
                        std::format("Reflection of SPIR-V shader stage '{}' failed enumerating output variables.",
                                    StageName(stage)));
                }

                if (ovCount) {
                    std::vector<SpvReflectInterfaceVariable *> outputVars(ovCount);
                    result = spvReflectEnumerateOutputVariables(&module, &ovCount, outputVars.data());
                    if (result != SPV_REFLECT_RESULT_SUCCESS) {
                        return Core::Fail(
                            std::format("Reflection of SPIR-V shader stage '{}' failed obtaining output variables.",
                                        StageName(stage)));
                    }

                    for (const SpvReflectInterfaceVariable *refvar : outputVars) {
                        if (!refvar) {
                            continue;
                        }
                        if (refvar->built_in != SpvBuiltInFragDepth) {
                            reflection.fragmentOutputMask |= 1u << refvar->location;
                        }
                    }
                }
            }

            std::uint32_t pcCount = 0;
            result = spvReflectEnumeratePushConstantBlocks(&module, &pcCount, nullptr);
            if (result != SPV_REFLECT_RESULT_SUCCESS) {
                return Core::Fail(std::format(
                    "Reflection of SPIR-V shader stage '{}' failed enumerating push constants.", StageName(stage)));
            }

            if (pcCount) {
                if (pcCount > 1) {
                    return Core::Fail(std::format("Reflection of SPIR-V shader stage '{}': Only one push constant is "
                                                  "supported, which should be the same across shader stages.",
                                                  StageName(stage)));
                }

                std::vector<SpvReflectBlockVariable *> pconstants(pcCount);
                result = spvReflectEnumeratePushConstantBlocks(&module, &pcCount, pconstants.data());
                if (result != SPV_REFLECT_RESULT_SUCCESS) {
                    return Core::Fail(std::format(
                        "Reflection of SPIR-V shader stage '{}' failed obtaining push constants.", StageName(stage)));
                }

                if (reflection.pushConstantSize && reflection.pushConstantSize != pconstants[0]->size) {
                    return Core::Fail(std::format("Reflection of SPIR-V shader stage '{}': Push constant block must "
                                                  "be the same across shader stages.",
                                                  StageName(stage)));
                }

                reflection.pushConstantSize = pconstants[0]->size;
                reflection.pushConstantStages = reflection.pushConstantStages | uniformStageFlags;
            }
        }
    }

    // Sort all uniform sets by binding.
    for (ReflectDescriptorSet &set : reflection.uniformSets) {
        std::sort(set.begin(), set.end());
    }

    SetFromShaderReflection(reflection);

    return {};
}

void ShaderContainer::SetFromShaderReflection(const ReflectShader &reflection) {
    m_ReflectionBindingSetUniformsCount.clear();
    m_ReflectionBindingSetUniformsData.clear();
    m_ReflectionSpecializationData.clear();
    m_ReflectionShaderStages.clear();

    m_ReflectionData.vertexInputMask = reflection.vertexInputMask;
    m_ReflectionData.fragmentOutputMask = reflection.fragmentOutputMask;
    m_ReflectionData.specializationConstantsCount =
        static_cast<std::uint32_t>(reflection.specializationConstants.size());
    m_ReflectionData.pipelineType = static_cast<std::uint32_t>(reflection.pipelineType);
    m_ReflectionData.hasMultiview = reflection.hasMultiview;
    m_ReflectionData.hasPhysicalStorageBufferAddresses = reflection.hasPhysicalStorageBufferAddresses;
    m_ReflectionData.hasDynamicBuffers = reflection.hasDynamicBuffers;
    m_ReflectionData.computeLocalSize[0] = reflection.computeLocalSize[0];
    m_ReflectionData.computeLocalSize[1] = reflection.computeLocalSize[1];
    m_ReflectionData.computeLocalSize[2] = reflection.computeLocalSize[2];
    m_ReflectionData.setCount = static_cast<std::uint32_t>(reflection.uniformSets.size());
    m_ReflectionData.pushConstantSize = reflection.pushConstantSize;
    m_ReflectionData.pushConstantStagesMask = static_cast<std::uint32_t>(reflection.pushConstantStages);
    m_ReflectionData.shaderNameLen = static_cast<std::uint32_t>(shaderName.length());

    ReflectionBindingData bindingData;
    for (const ReflectDescriptorSet &uniformSet : reflection.uniformSets) {
        for (const ReflectUniform &uniform : uniformSet) {
            bindingData.type = static_cast<std::uint32_t>(uniform.type);
            bindingData.binding = uniform.binding;
            bindingData.stages = static_cast<std::uint32_t>(uniform.stages);
            bindingData.length = uniform.length;
            bindingData.writable = uniform.writable;
            bindingData.textureType = static_cast<std::uint32_t>(uniform.textureType);
            bindingData.textureFormat = static_cast<std::uint32_t>(uniform.textureFormat);
            m_ReflectionBindingSetUniformsData.push_back(bindingData);
        }

        m_ReflectionBindingSetUniformsCount.push_back(static_cast<std::uint32_t>(uniformSet.size()));
    }

    ReflectionSpecializationData specializationData;
    for (const ReflectSpecializationConstant &spec : reflection.specializationConstants) {
        specializationData.type = static_cast<std::uint32_t>(spec.type);
        specializationData.constantId = spec.constantId;
        specializationData.intValue = spec.intValue;
        specializationData.stageFlags = static_cast<std::uint32_t>(spec.stages);
        m_ReflectionSpecializationData.push_back(specializationData);
    }

    for (std::uint32_t i = 0; i < kShaderStageCount; i++) {
        if (HasAll(reflection.stagesBits, StageBit(ShaderStage(i)))) {
            m_ReflectionShaderStages.push_back(i);
        }
    }

    m_ReflectionData.stageCount = static_cast<std::uint32_t>(m_ReflectionShaderStages.size());

    SetFromShaderReflectionPost(reflection);
}

bool ShaderContainer::SetCodeFromSpirv(std::string_view name, std::span<const ShaderStageSpirvData> spirv) {
    ReflectShader shader;
    if (auto reflected = ReflectSpirv(name, spirv, shader); !reflected) {
        return Failed(reflected.GetError().message);
    }
    return SetCodeFromSpirvStages(shader);
}

ShaderReflection ShaderContainer::GetShaderReflection() const {
    ShaderReflection shaderRefl;
    shaderRefl.pushConstantSize = m_ReflectionData.pushConstantSize;
    shaderRefl.pushConstantStages = static_cast<ShaderStages>(m_ReflectionData.pushConstantStagesMask);
    shaderRefl.vertexInputMask = m_ReflectionData.vertexInputMask;
    shaderRefl.fragmentOutputMask = m_ReflectionData.fragmentOutputMask;
    shaderRefl.pipelineType = static_cast<PipelineType>(m_ReflectionData.pipelineType);
    shaderRefl.hasMultiview = m_ReflectionData.hasMultiview;
    shaderRefl.hasPhysicalStorageBufferAddresses = m_ReflectionData.hasPhysicalStorageBufferAddresses;
    shaderRefl.hasDynamicBuffers = m_ReflectionData.hasDynamicBuffers;
    shaderRefl.computeLocalSize[0] = m_ReflectionData.computeLocalSize[0];
    shaderRefl.computeLocalSize[1] = m_ReflectionData.computeLocalSize[1];
    shaderRefl.computeLocalSize[2] = m_ReflectionData.computeLocalSize[2];
    shaderRefl.uniformSets.resize(m_ReflectionData.setCount);

    RUNIC_ASSERT(m_ReflectionBindingSetUniformsCount.size() == m_ReflectionData.setCount &&
                 "The amount of elements in the reflection and the shader container can't be different.");
    std::uint32_t uniformIndex = 0;
    for (std::uint32_t i = 0; i < m_ReflectionData.setCount; i++) {
        std::vector<ShaderUniform> &uniformSet = shaderRefl.uniformSets[i];
        const std::uint32_t uniformsCount = m_ReflectionBindingSetUniformsCount[i];
        uniformSet.resize(uniformsCount);
        for (std::uint32_t j = 0; j < uniformsCount; j++) {
            const ReflectionBindingData &binding = m_ReflectionBindingSetUniformsData[uniformIndex++];
            ShaderUniform &uniform = uniformSet[j];
            uniform.type = static_cast<UniformType>(binding.type);
            uniform.writable = binding.writable;
            uniform.length = binding.length;
            uniform.binding = binding.binding;
            uniform.stages = static_cast<ShaderStages>(binding.stages);
            uniform.textureType = static_cast<TextureType>(binding.textureType);
            uniform.textureFormat = static_cast<DataFormat>(binding.textureFormat);
        }
    }

    shaderRefl.specializationConstants.resize(m_ReflectionData.specializationConstantsCount);
    for (std::uint32_t i = 0; i < m_ReflectionData.specializationConstantsCount; i++) {
        const ReflectionSpecializationData &spec = m_ReflectionSpecializationData[i];
        ShaderSpecializationConstant &sc = shaderRefl.specializationConstants[i];
        sc.type = static_cast<SpecializationConstantType>(spec.type);
        sc.constantId = spec.constantId;
        sc.intValue = spec.intValue;
        sc.stages = static_cast<ShaderStages>(spec.stageFlags);
    }

    shaderRefl.stagesVector.resize(m_ReflectionData.stageCount);
    for (std::uint32_t i = 0; i < m_ReflectionData.stageCount; i++) {
        const auto stage = static_cast<ShaderStage>(m_ReflectionShaderStages[i]);
        shaderRefl.stagesVector[i] = stage;
        shaderRefl.stagesBits = shaderRefl.stagesBits | StageBit(stage);
    }

    return shaderRefl;
}

bool ShaderContainer::FromBytes(std::span<const std::uint8_t> bytes) {
    const std::uint8_t *bytesPtr = bytes.data();
    const std::uint64_t size = bytes.size();
    std::uint64_t bytesOffset = 0;

    // Read container header.
    if (bytesOffset + sizeof(ContainerHeader) > size) {
        return Failed("Not enough bytes for a container header in shader container.");
    }
    std::memcpy(&m_ContainerHeader, &bytesPtr[bytesOffset], sizeof(ContainerHeader));
    bytesOffset += sizeof(ContainerHeader);
    bytesOffset += FromBytesHeaderExtraData(&bytesPtr[bytesOffset]);

    if (m_ContainerHeader.magicNumber != kContainerMagicNumber) {
        return Failed("Incorrect magic number in shader container.");
    }
    if (m_ContainerHeader.version > kContainerVersion) {
        return Failed("Unsupported version in shader container.");
    }
    if (m_ContainerHeader.format != Format()) {
        return Failed("Incorrect format in shader container.");
    }
    if (m_ContainerHeader.formatVersion > FormatVersion()) {
        return Failed("Unsupported format version in shader container.");
    }

    // Adjust shaders to the size indicated by the container header.
    shaders.resize(m_ContainerHeader.shaderCount);

    // Read reflection data.
    if (bytesOffset + sizeof(ReflectionData) > size) {
        return Failed("Not enough bytes for reflection data in shader container.");
    }
    std::memcpy(&m_ReflectionData, &bytesPtr[bytesOffset], sizeof(ReflectionData));
    bytesOffset += sizeof(ReflectionData);
    bytesOffset += FromBytesReflectionExtraData(&bytesPtr[bytesOffset]);

    // Read shader name.
    if (bytesOffset + m_ReflectionData.shaderNameLen > size) {
        return Failed("Not enough bytes for shader name in shader container.");
    }
    if (m_ReflectionData.shaderNameLen > 0) {
        shaderName.assign(reinterpret_cast<const char *>(&bytesPtr[bytesOffset]), m_ReflectionData.shaderNameLen);
        bytesOffset = AlignedTo(bytesOffset + m_ReflectionData.shaderNameLen, kAlignment);
    } else {
        shaderName.clear();
    }

    m_ReflectionBindingSetUniformsCount.resize(m_ReflectionData.setCount);
    m_ReflectionBindingSetUniformsData.clear();

    std::uint32_t uniformIndex = 0;
    for (std::uint32_t i = 0; i < m_ReflectionData.setCount; i++) {
        if (bytesOffset + sizeof(std::uint32_t) > size) {
            return Failed("Not enough bytes for uniform set count in shader container.");
        }
        std::uint32_t uniformsCount = 0;
        std::memcpy(&uniformsCount, &bytesPtr[bytesOffset], sizeof(uniformsCount));
        m_ReflectionBindingSetUniformsCount[i] = uniformsCount;
        bytesOffset += sizeof(std::uint32_t);

        m_ReflectionBindingSetUniformsData.resize(m_ReflectionBindingSetUniformsData.size() + uniformsCount);
        bytesOffset += FromBytesReflectionBindingUniformExtraDataStart(&bytesPtr[bytesOffset]);

        for (std::uint32_t j = 0; j < uniformsCount; j++) {
            if (bytesOffset + sizeof(ReflectionBindingData) > size) {
                return Failed("Not enough bytes for uniform in shader container.");
            }
            std::memcpy(&m_ReflectionBindingSetUniformsData[uniformIndex], &bytesPtr[bytesOffset],
                        sizeof(ReflectionBindingData));
            bytesOffset += sizeof(ReflectionBindingData);
            bytesOffset += FromBytesReflectionBindingUniformExtraData(&bytesPtr[bytesOffset], uniformIndex);
            uniformIndex++;
        }
    }

    m_ReflectionSpecializationData.resize(m_ReflectionData.specializationConstantsCount);
    bytesOffset += FromBytesReflectionSpecializationExtraDataStart(&bytesPtr[bytesOffset]);

    for (std::uint32_t i = 0; i < m_ReflectionData.specializationConstantsCount; i++) {
        if (bytesOffset + sizeof(ReflectionSpecializationData) > size) {
            return Failed("Not enough bytes for specialization in shader container.");
        }
        std::memcpy(&m_ReflectionSpecializationData[i], &bytesPtr[bytesOffset], sizeof(ReflectionSpecializationData));
        bytesOffset += sizeof(ReflectionSpecializationData);
        bytesOffset += FromBytesReflectionSpecializationExtraData(&bytesPtr[bytesOffset], i);
    }

    const std::uint32_t stageCount = m_ReflectionData.stageCount;
    if (stageCount > 0) {
        if (bytesOffset + stageCount * sizeof(std::uint32_t) > size) {
            return Failed("Not enough bytes for stages in shader container.");
        }
        m_ReflectionShaderStages.resize(stageCount);
        bytesOffset += FromBytesShaderExtraDataStart(&bytesPtr[bytesOffset]);
        std::memcpy(m_ReflectionShaderStages.data(), &bytesPtr[bytesOffset], stageCount * sizeof(std::uint32_t));
        bytesOffset += stageCount * sizeof(std::uint32_t);
    }

    // Read shaders.
    for (std::size_t i = 0; i < shaders.size(); i++) {
        if (bytesOffset + sizeof(ShaderHeader) > size) {
            return Failed("Not enough bytes for shader header in shader container.");
        }
        ShaderHeader header;
        std::memcpy(&header, &bytesPtr[bytesOffset], sizeof(ShaderHeader));
        bytesOffset += sizeof(ShaderHeader);

        if (bytesOffset + header.codeCompressedSize > size) {
            return Failed("Not enough bytes for a shader in shader container.");
        }
        Shader &shader = shaders[i];
        shader.shaderStage = static_cast<ShaderStage>(header.shaderStage);
        shader.codeCompressionFlags = header.codeCompressionFlags;
        shader.codeDecompressedSize = header.codeDecompressedSize;
        shader.codeCompressedBytes.assign(&bytesPtr[bytesOffset], &bytesPtr[bytesOffset] + header.codeCompressedSize);
        bytesOffset = AlignedTo(bytesOffset + header.codeCompressedSize, kAlignment);
        bytesOffset += FromBytesShaderExtraData(&bytesPtr[bytesOffset], static_cast<std::uint32_t>(i));
    }

    bytesOffset += FromBytesFooterExtraData(&bytesPtr[bytesOffset]);

    if (bytesOffset != size) {
        return Failed("Amount of bytes in the container does not match the amount of bytes read.");
    }
    return true;
}

std::vector<std::uint8_t> ShaderContainer::ToBytes() const {
    // The exact size the container takes.
    std::uint64_t totalSize = 0;
    totalSize += sizeof(ContainerHeader) + ToBytesHeaderExtraData(nullptr);
    totalSize += sizeof(ReflectionData) + ToBytesReflectionExtraData(nullptr);
    totalSize += AlignedTo(m_ReflectionData.shaderNameLen, kAlignment);
    totalSize += m_ReflectionBindingSetUniformsCount.size() * sizeof(std::uint32_t);
    totalSize += m_ReflectionBindingSetUniformsData.size() * sizeof(ReflectionBindingData);
    totalSize += m_ReflectionSpecializationData.size() * sizeof(ReflectionSpecializationData);
    totalSize += m_ReflectionShaderStages.size() * sizeof(std::uint32_t);

    for (std::uint32_t i = 0; i < m_ReflectionBindingSetUniformsData.size(); i++) {
        totalSize += ToBytesReflectionBindingUniformExtraData(nullptr, i);
    }

    for (std::uint32_t i = 0; i < m_ReflectionSpecializationData.size(); i++) {
        totalSize += ToBytesReflectionSpecializationExtraData(nullptr, i);
    }

    for (std::uint32_t i = 0; i < shaders.size(); i++) {
        totalSize += sizeof(ShaderHeader);
        totalSize += shaders[i].codeCompressedBytes.size();
        totalSize = AlignedTo(totalSize, kAlignment);
        totalSize += ToBytesShaderExtraData(nullptr, i);
    }

    totalSize += ToBytesFooterExtraData(nullptr);

    // The array that holds it, zeroed.
    std::vector<std::uint8_t> bytes(totalSize);

    std::uint64_t bytesOffset = 0;
    std::uint8_t *bytesPtr = bytes.data();
    ContainerHeader outHeader;
    outHeader.magicNumber = kContainerMagicNumber;
    outHeader.version = kContainerVersion;
    outHeader.format = Format();
    outHeader.formatVersion = FormatVersion();
    outHeader.shaderCount = static_cast<std::uint32_t>(shaders.size());
    std::memcpy(&bytesPtr[bytesOffset], &outHeader, sizeof(ContainerHeader));
    bytesOffset += sizeof(ContainerHeader);
    bytesOffset += ToBytesHeaderExtraData(&bytesPtr[bytesOffset]);

    std::memcpy(&bytesPtr[bytesOffset], &m_ReflectionData, sizeof(ReflectionData));
    bytesOffset += sizeof(ReflectionData);
    bytesOffset += ToBytesReflectionExtraData(&bytesPtr[bytesOffset]);

    if (!shaderName.empty()) {
        std::memcpy(&bytesPtr[bytesOffset], shaderName.data(), m_ReflectionData.shaderNameLen);
        bytesOffset = AlignedTo(bytesOffset + m_ReflectionData.shaderNameLen, kAlignment);
    }

    std::uint32_t uniformIndex = 0;
    for (std::uint32_t uniformCount : m_ReflectionBindingSetUniformsCount) {
        std::memcpy(&bytesPtr[bytesOffset], &uniformCount, sizeof(uniformCount));
        bytesOffset += sizeof(std::uint32_t);

        for (std::uint32_t i = 0; i < uniformCount; i++) {
            std::memcpy(&bytesPtr[bytesOffset], &m_ReflectionBindingSetUniformsData[uniformIndex],
                        sizeof(ReflectionBindingData));
            bytesOffset += sizeof(ReflectionBindingData);
            bytesOffset += ToBytesReflectionBindingUniformExtraData(&bytesPtr[bytesOffset], uniformIndex);
            uniformIndex++;
        }
    }

    for (std::uint32_t i = 0; i < m_ReflectionSpecializationData.size(); i++) {
        std::memcpy(&bytesPtr[bytesOffset], &m_ReflectionSpecializationData[i], sizeof(ReflectionSpecializationData));
        bytesOffset += sizeof(ReflectionSpecializationData);
        bytesOffset += ToBytesReflectionSpecializationExtraData(&bytesPtr[bytesOffset], i);
    }

    if (!m_ReflectionShaderStages.empty()) {
        const std::size_t stageCount = m_ReflectionShaderStages.size();
        std::memcpy(&bytesPtr[bytesOffset], m_ReflectionShaderStages.data(), stageCount * sizeof(std::uint32_t));
        bytesOffset += stageCount * sizeof(std::uint32_t);
    }

    for (std::uint32_t i = 0; i < shaders.size(); i++) {
        const Shader &shader = shaders[i];
        ShaderHeader header;
        header.shaderStage = static_cast<std::uint32_t>(shader.shaderStage);
        header.codeCompressedSize = static_cast<std::uint32_t>(shader.codeCompressedBytes.size());
        header.codeCompressionFlags = shader.codeCompressionFlags;
        header.codeDecompressedSize = shader.codeDecompressedSize;
        std::memcpy(&bytesPtr[bytesOffset], &header, sizeof(ShaderHeader));
        bytesOffset += sizeof(ShaderHeader);
        if (!shader.codeCompressedBytes.empty()) {
            std::memcpy(&bytesPtr[bytesOffset], shader.codeCompressedBytes.data(), shader.codeCompressedBytes.size());
        }
        bytesOffset = AlignedTo(bytesOffset + shader.codeCompressedBytes.size(), kAlignment);
        bytesOffset += ToBytesShaderExtraData(&bytesPtr[bytesOffset], i);
    }

    bytesOffset += ToBytesFooterExtraData(&bytesPtr[bytesOffset]);

    if (bytesOffset != totalSize) {
        Failed("Amount of bytes written does not match the amount of bytes reserved for the container.");
        return {};
    }
    return bytes;
}

bool ShaderContainer::CompressCode(const std::uint8_t *decompressedBytes, std::uint32_t decompressedSize,
                                   std::uint8_t *compressedBytes, std::uint32_t *compressedSize,
                                   std::uint32_t *compressedFlags) const {
    RUNIC_ASSERT(decompressedBytes != nullptr);
    RUNIC_ASSERT(decompressedSize > 0);
    RUNIC_ASSERT(compressedBytes != nullptr);
    RUNIC_ASSERT(compressedSize != nullptr);
    RUNIC_ASSERT(compressedFlags != nullptr);

    *compressedFlags = 0;

    // Godot's Compression::compress in MODE_ZSTD, at its default level and without long distance matching.
    std::vector<std::uint8_t> zstdBytes(ZSTD_compressBound(decompressedSize));
    ZSTD_CCtx *cctx = ZSTD_createCCtx();
    ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, kZstdLevel);
    const std::size_t zstdSize =
        ZSTD_compressCCtx(cctx, zstdBytes.data(), zstdBytes.size(), decompressedBytes, decompressedSize, kZstdLevel);
    ZSTD_freeCCtx(cctx);
    if (!ZSTD_isError(zstdSize) && zstdSize > 0 && static_cast<std::uint32_t>(zstdSize) < decompressedSize) {
        // Only Zstd when it actually compresses.
        std::memcpy(compressedBytes, zstdBytes.data(), zstdSize);
        *compressedSize = static_cast<std::uint32_t>(zstdSize);
        *compressedFlags |= kCompressionFlagZstd;
    } else {
        // The input as it is.
        std::memcpy(compressedBytes, decompressedBytes, decompressedSize);
        *compressedSize = decompressedSize;
    }

    return true;
}

bool ShaderContainer::DecompressCode(const std::uint8_t *compressedBytes, std::uint32_t compressedSize,
                                     std::uint32_t compressedFlags, std::uint8_t *decompressedBytes,
                                     std::uint32_t decompressedSize) const {
    RUNIC_ASSERT(compressedBytes != nullptr);
    RUNIC_ASSERT(compressedSize > 0);
    RUNIC_ASSERT(decompressedBytes != nullptr);
    RUNIC_ASSERT(decompressedSize > 0);

    const bool usesZstd = compressedFlags & kCompressionFlagZstd;
    if (usesZstd) {
        // Godot's Compression::decompress: a thread's own context, without long distance matching.
        thread_local std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> context(ZSTD_createDCtx(), &ZSTD_freeDCtx);
        const std::size_t ret =
            ZSTD_decompressDCtx(context.get(), decompressedBytes, decompressedSize, compressedBytes, compressedSize);
        if (ZSTD_isError(ret) || ret == 0) {
            return Failed("Malformed zstd input for decompressing shader code.");
        }
    } else {
        std::memcpy(decompressedBytes, compressedBytes, std::min(compressedSize, decompressedSize));
    }

    return true;
}

ShaderContainer::ShaderContainer() = default;

ShaderContainer::~ShaderContainer() = default;

template struct ShaderContainer::ReflectSymbol<SpvReflectDescriptorBinding>;
template struct ShaderContainer::ReflectSymbol<SpvReflectSpecializationConstant>;

} // namespace Runic::Renderer::Detail
