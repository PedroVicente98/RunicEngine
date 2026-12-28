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
#include "Shaders/ShaderReflection.hpp"

#include <spirv_reflect.h>

#include <algorithm>
#include <format>
#include <map>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::uint32_t kSingleDescriptor = 1;
constexpr std::uint32_t kRuntimeSizedArray = 0; // SPIRV-Reflect's count for "uint values[]"
constexpr const char *kUnnamedBinding = "";     // a binding SPIRV-Reflect found no name for

ShaderStages ToStages(ShaderStage stage) {
    switch (stage) {
    case ShaderStage::Vertex:
        return ShaderStages::Vertex;
    case ShaderStage::Fragment:
        return ShaderStages::Fragment;
    case ShaderStage::Compute:
        return ShaderStages::Compute;
    }
    return ShaderStages::None;
}

std::string_view StageName(ShaderStage stage) {
    switch (stage) {
    case ShaderStage::Vertex:
        return "vertex";
    case ShaderStage::Fragment:
        return "fragment";
    case ShaderStage::Compute:
        return "compute";
    }
    return {};
}

constexpr std::uint32_t kMaxVertexInputLocations = 64; // the bits of ShaderLayout::vertexInputMask

// The descriptor types a Runic shader may declare (Godot's mapping in reflect_spirv); the texel
// buffers and input attachments Godot also maps arrive when a rung uses them.
// Godot 4.8's _spv_image_dim_to_texture_type. Runic has no 1D textures, so a 1D image is, like Godot's other
// dimensions, no valid texture type.
std::optional<TextureType> ToTextureType(SpvDim dim, bool arrayed) {
    switch (dim) {
    case SpvDim2D:
        return arrayed ? TextureType::Texture2DArray : TextureType::Texture2D;
    case SpvDim3D:
        return TextureType::Texture3D;
    case SpvDimCube:
        return arrayed ? TextureType::TextureCubeArray : TextureType::TextureCube;
    default:
        return std::nullopt;
    }
}

bool IsImage(UniformType type) {
    return type == UniformType::SamplerWithTexture || type == UniformType::Texture || type == UniformType::StorageImage;
}

std::optional<UniformType> ToUniformType(SpvReflectDescriptorType type) {
    switch (type) {
    case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER:
        return UniformType::Sampler;
    case SPV_REFLECT_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
        return UniformType::SamplerWithTexture;
    case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
        return UniformType::Texture;
    case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_IMAGE:
        return UniformType::StorageImage;
    case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
        return UniformType::UniformBuffer;
    case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER:
        return UniformType::StorageBuffer;
    default:
        return std::nullopt;
    }
}

// A storage buffer or image is writable unless it (or its block) is declared readonly; the other
// types are never written.
bool IsWritable(const SpvReflectDescriptorBinding &binding, UniformType type) {
    const bool nonWritable = (binding.decoration_flags & SPV_REFLECT_DECORATION_NON_WRITABLE) != 0;
    switch (type) {
    case UniformType::StorageImage:
        return !nonWritable;
    case UniformType::StorageBuffer:
        return !nonWritable &&
               (binding.block.decoration_flags & SPV_REFLECT_DECORATION_NON_WRITABLE) == 0;
    default:
        return false;
    }
}

// SPIRV-Reflect's module, destroyed with the scope.
struct ReflectModule {
    SpvReflectShaderModule module{};
    bool created = false;
    ReflectModule(const ReflectModule &) = delete;
    ReflectModule &operator=(const ReflectModule &) = delete;
    explicit ReflectModule(std::span<const std::uint32_t> spirv) {
        created = spvReflectCreateShaderModule(spirv.size_bytes(), spirv.data(), &module) ==
                  SPV_REFLECT_RESULT_SUCCESS;
    }
    ~ReflectModule() {
        if (created) {
            spvReflectDestroyShaderModule(&module);
        }
    }
};

} // namespace

Core::Result<ShaderLayout> ReflectShader(std::span<const ShaderStageCode> stages) {
    // set -> binding -> what the stages declare there
    std::map<std::uint32_t, std::map<std::uint32_t, UniformBinding>> sets;
    std::optional<std::uint32_t> pushConstantBytes;
    std::uint64_t vertexInputMask = 0;

    for (const ShaderStageCode &stage : stages) {
        ReflectModule reflected(stage.spirv);
        if (!reflected.created) {
            return Core::Fail(std::format("the {} stage is not SPIR-V SPIRV-Reflect can read",
                                          StageName(stage.stage)));
        }
        std::uint32_t count = 0;
        spvReflectEnumerateDescriptorBindings(&reflected.module, &count, nullptr);
        std::vector<SpvReflectDescriptorBinding *> bindings(count);
        spvReflectEnumerateDescriptorBindings(&reflected.module, &count, bindings.data());

        for (const SpvReflectDescriptorBinding *binding : bindings) {
            const std::optional<UniformType> type = ToUniformType(binding->descriptor_type);
            if (!type) {
                return Core::Fail(std::format(
                    "set {} binding {} ({} stage): a descriptor type the renderer does not support",
                    binding->set, binding->binding, StageName(stage.stage)));
            }
            UniformBinding found;
            found.binding = binding->binding;
            found.type = *type;
            found.stages = ToStages(stage.stage);
            found.writable = IsWritable(*binding, *type);
            found.arraySize = binding->count == kRuntimeSizedArray ? kSingleDescriptor : binding->count;
            // Gather the texture type for runtime validation when creating uniform sets (Godot 4.8).
            if (IsImage(*type)) {
                found.textureType = ToTextureType(binding->image.dim, binding->image.arrayed != 0);
                if (!found.textureType) {
                    return Core::Fail(
                        std::format("On shader stage '{}', uniform '{}' does not have a valid texture type.",
                                    StageName(stage.stage), binding->name ? binding->name : kUnnamedBinding));
                }
            }

            auto &set = sets[binding->set];
            const auto existing = set.find(binding->binding);
            if (existing == set.end()) {
                set.emplace(binding->binding, found);
                continue;
            }
            UniformBinding &merged = existing->second;
            if (merged.type != found.type || merged.arraySize != found.arraySize) {
                return Core::Fail(std::format(
                    "set {} binding {}: the {} stage declares another type or array size",
                    binding->set, binding->binding, StageName(stage.stage)));
            }
            merged.stages = merged.stages | found.stages;
            merged.writable = merged.writable || found.writable;
        }

        if (stage.stage == ShaderStage::Vertex) {
            spvReflectEnumerateInputVariables(&reflected.module, &count, nullptr);
            std::vector<SpvReflectInterfaceVariable *> inputs(count);
            spvReflectEnumerateInputVariables(&reflected.module, &count, inputs.data());
            for (const SpvReflectInterfaceVariable *input : inputs) {
                const bool builtIn = (input->decoration_flags & SPV_REFLECT_DECORATION_BUILT_IN) != 0;
                if (!builtIn && input->location < kMaxVertexInputLocations) {
                    vertexInputMask |= std::uint64_t{1} << input->location;
                }
            }
        }

        spvReflectEnumeratePushConstantBlocks(&reflected.module, &count, nullptr);
        std::vector<SpvReflectBlockVariable *> blocks(count);
        spvReflectEnumeratePushConstantBlocks(&reflected.module, &count, blocks.data());
        for (const SpvReflectBlockVariable *block : blocks) {
            if (pushConstantBytes && *pushConstantBytes != block->size) {
                return Core::Fail(std::format(
                    "the {} stage's push constants are {} bytes, another stage's {}",
                    StageName(stage.stage), block->size, *pushConstantBytes));
            }
            pushConstantBytes = block->size;
        }
    }

    ShaderLayout layout;
    for (const auto &[setIndex, bindings] : sets) {
        layout.uniformSets.resize(std::max<std::size_t>(layout.uniformSets.size(), setIndex + 1));
        for (const auto &[bindingIndex, binding] : bindings) {
            layout.uniformSets[setIndex].push_back(binding);
        }
    }
    layout.pushConstantBytes = pushConstantBytes.value_or(0);
    layout.vertexInputMask = vertexInputMask;
    return layout;
}

} // namespace Runic::Renderer::Detail
