/****************/
/**** SHADER ****/
/****************/

namespace {
constexpr std::array<VkShaderStageFlagBits, kShaderStageCount> kRdStageToVkShaderStageBits = {
    VK_SHADER_STAGE_VERTEX_BIT,
    VK_SHADER_STAGE_FRAGMENT_BIT,
    VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT,
    VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
    VK_SHADER_STAGE_COMPUTE_BIT,
    VK_SHADER_STAGE_RAYGEN_BIT_KHR,
    VK_SHADER_STAGE_ANY_HIT_BIT_KHR,
    VK_SHADER_STAGE_CLOSEST_HIT_BIT_KHR,
    VK_SHADER_STAGE_MISS_BIT_KHR,
    VK_SHADER_STAGE_INTERSECTION_BIT_KHR,
};

// The immutable sampler IDs are VkSampler handles, read in place as Godot does.
static_assert(sizeof(VkSampler) == sizeof(std::uint64_t));

constexpr std::uint32_t kOneDescriptor = 1;
constexpr std::uint32_t kPlaceholderBinding = 0;
constexpr std::uint32_t kOnePushConstantRange = 1;
constexpr const char *kShaderEntryPoint = "main";

constexpr ShaderStages StageBit(std::uint32_t stage) { return static_cast<ShaderStages>(1U << stage); }
const char *StageName(ShaderStage stage) { return ShaderStageName(stage); }
} // namespace

DriverShaderId VulkanDriver::ShaderCreateFromContainer(const ShaderContainer &shaderContainer,
                                                       std::span<const ImmutableSampler> immutableSamplers) {
    const ShaderReflection shaderRefl = shaderContainer.GetShaderReflection();
    ShaderInfo shaderInfo;
    shaderInfo.name = shaderContainer.shaderName;

    for (std::uint32_t i = 0; i < kShaderStageCount; i++) {
        if (HasAll(shaderRefl.pushConstantStages, StageBit(i))) {
            shaderInfo.vkPushConstantStages |= kRdStageToVkShaderStageBits[i];
        }
    }

    // Set bindings.
    std::vector<std::vector<VkDescriptorSetLayoutBinding>> vkSetBindings;
    vkSetBindings.resize(shaderRefl.uniformSets.size());
    for (std::uint32_t i = 0; i < shaderRefl.uniformSets.size(); i++) {
        for (std::uint32_t j = 0; j < shaderRefl.uniformSets[i].size(); j++) {
            const ShaderUniform &uniform = shaderRefl.uniformSets[i][j];
            VkDescriptorSetLayoutBinding layoutBinding = {};
            layoutBinding.binding = uniform.binding;
            layoutBinding.descriptorCount = kOneDescriptor;
            for (std::uint32_t k = 0; k < kShaderStageCount; k++) {
                if (HasAll(uniform.stages, StageBit(k))) {
                    layoutBinding.stageFlags |= kRdStageToVkShaderStageBits[k];
                }
            }

            switch (uniform.type) {
            case UniformType::Sampler: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
                layoutBinding.descriptorCount = uniform.length;
                // Immutable samplers: here they get set in the layoutbinding, given that they will not be changed
                // later.
                constexpr int kNoImmutableBinding = -1;
                int immutableBindIndex = kNoImmutableBinding;
                if (m_ImmutableSamplersEnabled && !immutableSamplers.empty()) {
                    for (std::size_t k = 0; k < immutableSamplers.size(); k++) {
                        if (immutableSamplers[k].binding == layoutBinding.binding) {
                            immutableBindIndex = static_cast<int>(k);
                            break;
                        }
                    }
                    if (immutableBindIndex >= 0) {
                        layoutBinding.pImmutableSamplers =
                            reinterpret_cast<const VkSampler *>(immutableSamplers[immutableBindIndex].ids.data());
                    }
                }
            } break;
            case UniformType::SamplerWithTexture: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                layoutBinding.descriptorCount = uniform.length;
            } break;
            case UniformType::Texture: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                layoutBinding.descriptorCount = uniform.length;
            } break;
            case UniformType::StorageImage: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                layoutBinding.descriptorCount = uniform.length;
            } break;
            case UniformType::TextureBuffer: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
                layoutBinding.descriptorCount = uniform.length;
            } break;
            case UniformType::ImageBuffer: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;
            } break;
            case UniformType::UniformBuffer: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            } break;
            case UniformType::UniformBufferDynamic: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            } break;
            case UniformType::StorageBuffer: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            } break;
            case UniformType::StorageBufferDynamic: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
            } break;
            case UniformType::InputAttachment: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
            } break;
            case UniformType::AccelerationStructure: {
                layoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            } break;
            default: {
                RUNIC_ASSERT(false);
            }
            }

            vkSetBindings[i].push_back(layoutBinding);
        }
    }

    // Modules.
    VkResult res = VK_SUCCESS;
    std::string errorText;
    std::vector<std::uint8_t> decompressedCode;
    VkShaderModule vkModule = VK_NULL_HANDLE;
    std::vector<std::uint8_t> decodedSpirv;
    const bool useRespv = kRespvEnabled && !m_ShaderContainerFormat.GetDebugInfoEnabled();
    const bool storeRespv = useRespv && !shaderRefl.specializationConstants.empty();
    const std::size_t stageCount = shaderRefl.stagesVector.size();
    shaderInfo.vkStagesCreateInfo.reserve(stageCount);
    shaderInfo.originalStageSize.reserve(stageCount);

    if (storeRespv) {
        shaderInfo.respvStageShaders.reserve(stageCount);
    }

    for (std::size_t i = 0; i < stageCount; i++) {
        const ShaderContainer::Shader &shader = shaderContainer.shaders[i];
        const bool requiresDecompression = (shader.codeDecompressedSize > 0);
        if (requiresDecompression) {
            decompressedCode.resize(shader.codeDecompressedSize);
            const bool decompressed = shaderContainer.DecompressCode(
                shader.codeCompressedBytes.data(), static_cast<std::uint32_t>(shader.codeCompressedBytes.size()),
                shader.codeCompressionFlags, decompressedCode.data(),
                static_cast<std::uint32_t>(decompressedCode.size()));
            if (!decompressed) {
                errorText =
                    std::format("Failed to decompress code on shader stage {}.", StageName(shaderRefl.stagesVector[i]));
                break;
            }
        }

        const std::uint8_t *smolvInput =
            requiresDecompression ? decompressedCode.data() : shader.codeCompressedBytes.data();
        const std::size_t smolvInputSize =
            requiresDecompression ? decompressedCode.size() : shader.codeCompressedBytes.size();
        if (shader.codeCompressionFlags & VulkanShaderContainer::kCompressionFlagSmolv) {
            decodedSpirv.resize(smolv::GetDecodedBufferSize(smolvInput, smolvInputSize));
            if (decodedSpirv.empty()) {
                errorText =
                    std::format("Malformed smolv input on shader stage {}.", StageName(shaderRefl.stagesVector[i]));
                break;
            }

            if (!smolv::Decode(smolvInput, smolvInputSize, decodedSpirv.data(), decodedSpirv.size())) {
                errorText =
                    std::format("Malformed smolv input on shader stage {}.", StageName(shaderRefl.stagesVector[i]));
                break;
            }
        } else {
            decodedSpirv.assign(smolvInput, smolvInput + smolvInputSize);
        }

        shaderInfo.originalStageSize.push_back(decodedSpirv.size());

        if (useRespv) {
            const bool inlineData = storeRespv || !kRespvOnlyInlineShadersWithSpecConstants;
            respv::Shader respvShader(decodedSpirv.data(), decodedSpirv.size(), inlineData);
            if (respvShader.empty()) {
                if (kRespvVerbose) {
                    RUNIC_LOG_INFO("RUNIC: vulkan: re-spirv failed to parse the shader, skipping optimization.");
                }
                if (storeRespv) {
                    shaderInfo.respvStageShaders.push_back(respv::Shader());
                }
            } else if (storeRespv) {
                shaderInfo.respvStageShaders.push_back(respvShader);
            } else {
                std::vector<std::uint8_t> respvOptimizedData;
                constexpr std::size_t kNoSpecConstants = 0;
                if (respv::Optimizer::run(respvShader, nullptr, kNoSpecConstants, respvOptimizedData)) {
                    if (kRespvVerbose) {
                        RUNIC_LOG_INFO("RUNIC: vulkan: re-spirv transformed the shader from {} bytes to {} bytes.",
                                       decodedSpirv.size(), respvOptimizedData.size());
                    }
                    decodedSpirv = std::move(respvOptimizedData);
                } else if (kRespvVerbose) {
                    RUNIC_LOG_INFO("RUNIC: vulkan: re-spirv failed to optimize the shader.");
                }
            }
        }

        VkShaderModuleCreateInfo shaderModuleCreateInfo = {};
        shaderModuleCreateInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        shaderModuleCreateInfo.codeSize = decodedSpirv.size();
        shaderModuleCreateInfo.pCode = reinterpret_cast<const std::uint32_t *>(decodedSpirv.data());

        {
            PowervrRogueShaderCrashWorkaroundLock lock(m_PowervrRogueShaderCrashWorkaroundMutex.get());
            res = vkCreateShaderModule(m_VkDevice, &shaderModuleCreateInfo,
                                       VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SHADER_MODULE), &vkModule);
        }

        if (res != VK_SUCCESS) {
            errorText = std::format("Error ({}) creating module for shader stage {}.", Raw(res),
                                    StageName(shaderRefl.stagesVector[i]));
            break;
        }

        VkPipelineShaderStageCreateInfo createInfo = {};
        createInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        createInfo.stage = kRdStageToVkShaderStageBits[static_cast<std::size_t>(shaderRefl.stagesVector[i])];
        createInfo.module = vkModule;
        createInfo.pName = kShaderEntryPoint;
        shaderInfo.vkStagesCreateInfo.push_back(createInfo);
    }

    // Descriptor sets.
    if (errorText.empty()) {
        // For Adreno 5XX driver bug.
        VkDescriptorSetLayoutBinding placeholderBinding = {};
        placeholderBinding.binding = kPlaceholderBinding;
        placeholderBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        placeholderBinding.descriptorCount = kOneDescriptor;
        placeholderBinding.stageFlags = VK_SHADER_STAGE_ALL;

        for (std::uint32_t i = 0; i < shaderRefl.uniformSets.size(); i++) {
            // Empty ones are fine if they were not used according to spec (binding count will be 0).
            VkDescriptorSetLayoutCreateInfo layoutCreateInfo = {};
            layoutCreateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            layoutCreateInfo.bindingCount = static_cast<std::uint32_t>(vkSetBindings[i].size());
            layoutCreateInfo.pBindings = PtrOrNull(vkSetBindings[i]);

            // ...not so fine on Adreno 5XX.
            if (m_Adreno5xxEmptyDescriptorSetLayoutWorkaround && layoutCreateInfo.bindingCount == 0) {
                layoutCreateInfo.bindingCount = kOneDescriptor;
                layoutCreateInfo.pBindings = &placeholderBinding;
            }

            VkDescriptorSetLayout layout = VK_NULL_HANDLE;
            res = vkCreateDescriptorSetLayout(
                m_VkDevice, &layoutCreateInfo,
                VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT), &layout);
            if (res != VK_SUCCESS) {
                errorText = std::format("Error ({}) creating descriptor set layout for set {}.", Raw(res), i);
                break;
            }

            shaderInfo.vkDescriptorSetLayouts.push_back(layout);
        }
    }

    if (errorText.empty()) {
        // Pipeline layout.
        VkPipelineLayoutCreateInfo pipelineLayoutCreateInfo = {};
        pipelineLayoutCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pipelineLayoutCreateInfo.setLayoutCount = static_cast<std::uint32_t>(shaderInfo.vkDescriptorSetLayouts.size());
        pipelineLayoutCreateInfo.pSetLayouts = PtrOrNull(shaderInfo.vkDescriptorSetLayouts);

        VkPushConstantRange pushConstantRange = {};
        if (shaderRefl.pushConstantSize > 0) {
            pushConstantRange.stageFlags = shaderInfo.vkPushConstantStages;
            pushConstantRange.size = shaderRefl.pushConstantSize;
            pipelineLayoutCreateInfo.pushConstantRangeCount = kOnePushConstantRange;
            pipelineLayoutCreateInfo.pPushConstantRanges = &pushConstantRange;
        }

        res = vkCreatePipelineLayout(m_VkDevice, &pipelineLayoutCreateInfo,
                                     VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE_LAYOUT),
                                     &shaderInfo.vkPipelineLayout);
        if (res != VK_SUCCESS) {
            errorText = std::format("Couldn't create Vulkan pipeline layout (VkResult error {}).", Raw(res));
        }
    }

    if (!errorText.empty()) {
        // Clean up if failed.
        for (const VkPipelineShaderStageCreateInfo &stage : shaderInfo.vkStagesCreateInfo) {
            vkDestroyShaderModule(m_VkDevice, stage.module,
                                  VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SHADER_MODULE));
        }
        for (VkDescriptorSetLayout layout : shaderInfo.vkDescriptorSetLayouts) {
            vkDestroyDescriptorSetLayout(m_VkDevice, layout,
                                         VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT));
        }

        RUNIC_LOG_ERROR("RUNIC: vulkan: {}", errorText);
        return DriverShaderId();
    }

    // Bookkeep.
    auto *shaderInfoPtr = new ShaderInfo(std::move(shaderInfo));
    return DriverShaderId{IdOf(shaderInfoPtr)};
}

void VulkanDriver::ShaderFree(DriverShaderId shader) {
    ShaderInfo *shaderInfo = As<ShaderInfo>(shader.id);

    for (VkDescriptorSetLayout layout : shaderInfo->vkDescriptorSetLayouts) {
        vkDestroyDescriptorSetLayout(m_VkDevice, layout,
                                     VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT));
    }

    vkDestroyPipelineLayout(m_VkDevice, shaderInfo->vkPipelineLayout,
                            VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE_LAYOUT));

    ShaderDestroyModules(shader);

    delete shaderInfo;
}

void VulkanDriver::ShaderDestroyModules(DriverShaderId shader) {
    ShaderInfo *si = As<ShaderInfo>(shader.id);

    for (VkPipelineShaderStageCreateInfo &stage : si->vkStagesCreateInfo) {
        if (stage.module) {
            vkDestroyShaderModule(m_VkDevice, stage.module,
                                  VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SHADER_MODULE));
            stage.module = VK_NULL_HANDLE;
        }
    }
    si->vkStagesCreateInfo.clear();
}
