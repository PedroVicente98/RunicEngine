// ----- PIPELINE -----

namespace {
constexpr std::array<VkPrimitiveTopology, static_cast<std::size_t>(PrimitiveTopology::TesselationPatch) + 1>
    kRdToVkPrimitive = {
        VK_PRIMITIVE_TOPOLOGY_POINT_LIST,
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST,
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_LINE_STRIP_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_PATCH_LIST,
};

// CullMode == VkCullModeFlagBits.
static_assert(Raw(CullMode::None) == VK_CULL_MODE_NONE);
static_assert(Raw(CullMode::Front) == VK_CULL_MODE_FRONT_BIT);
static_assert(Raw(CullMode::Back) == VK_CULL_MODE_BACK_BIT);

// StencilOp == VkStencilOp.
static_assert(Raw(StencilOp::Keep) == VK_STENCIL_OP_KEEP);
static_assert(Raw(StencilOp::Zero) == VK_STENCIL_OP_ZERO);
static_assert(Raw(StencilOp::Replace) == VK_STENCIL_OP_REPLACE);
static_assert(Raw(StencilOp::IncrementAndClamp) == VK_STENCIL_OP_INCREMENT_AND_CLAMP);
static_assert(Raw(StencilOp::DecrementAndClamp) == VK_STENCIL_OP_DECREMENT_AND_CLAMP);
static_assert(Raw(StencilOp::Invert) == VK_STENCIL_OP_INVERT);
static_assert(Raw(StencilOp::IncrementAndWrap) == VK_STENCIL_OP_INCREMENT_AND_WRAP);
static_assert(Raw(StencilOp::DecrementAndWrap) == VK_STENCIL_OP_DECREMENT_AND_WRAP);

// LogicOp == VkLogicOp.
static_assert(Raw(LogicOp::Clear) == VK_LOGIC_OP_CLEAR);
static_assert(Raw(LogicOp::And) == VK_LOGIC_OP_AND);
static_assert(Raw(LogicOp::AndReverse) == VK_LOGIC_OP_AND_REVERSE);
static_assert(Raw(LogicOp::Copy) == VK_LOGIC_OP_COPY);
static_assert(Raw(LogicOp::AndInverted) == VK_LOGIC_OP_AND_INVERTED);
static_assert(Raw(LogicOp::NoOp) == VK_LOGIC_OP_NO_OP);
static_assert(Raw(LogicOp::Xor) == VK_LOGIC_OP_XOR);
static_assert(Raw(LogicOp::Or) == VK_LOGIC_OP_OR);
static_assert(Raw(LogicOp::Nor) == VK_LOGIC_OP_NOR);
static_assert(Raw(LogicOp::Equivalent) == VK_LOGIC_OP_EQUIVALENT);
static_assert(Raw(LogicOp::Invert) == VK_LOGIC_OP_INVERT);
static_assert(Raw(LogicOp::OrReverse) == VK_LOGIC_OP_OR_REVERSE);
static_assert(Raw(LogicOp::CopyInverted) == VK_LOGIC_OP_COPY_INVERTED);
static_assert(Raw(LogicOp::OrInverted) == VK_LOGIC_OP_OR_INVERTED);
static_assert(Raw(LogicOp::Nand) == VK_LOGIC_OP_NAND);
static_assert(Raw(LogicOp::Set) == VK_LOGIC_OP_SET);

// BlendFactor == VkBlendFactor.
static_assert(Raw(BlendFactor::Zero) == VK_BLEND_FACTOR_ZERO);
static_assert(Raw(BlendFactor::One) == VK_BLEND_FACTOR_ONE);
static_assert(Raw(BlendFactor::SrcColor) == VK_BLEND_FACTOR_SRC_COLOR);
static_assert(Raw(BlendFactor::OneMinusSrcColor) == VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR);
static_assert(Raw(BlendFactor::DstColor) == VK_BLEND_FACTOR_DST_COLOR);
static_assert(Raw(BlendFactor::OneMinusDstColor) == VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR);
static_assert(Raw(BlendFactor::SrcAlpha) == VK_BLEND_FACTOR_SRC_ALPHA);
static_assert(Raw(BlendFactor::OneMinusSrcAlpha) == VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA);
static_assert(Raw(BlendFactor::DstAlpha) == VK_BLEND_FACTOR_DST_ALPHA);
static_assert(Raw(BlendFactor::OneMinusDstAlpha) == VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA);
static_assert(Raw(BlendFactor::ConstantColor) == VK_BLEND_FACTOR_CONSTANT_COLOR);
static_assert(Raw(BlendFactor::OneMinusConstantColor) == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR);
static_assert(Raw(BlendFactor::ConstantAlpha) == VK_BLEND_FACTOR_CONSTANT_ALPHA);
static_assert(Raw(BlendFactor::OneMinusConstantAlpha) == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA);
static_assert(Raw(BlendFactor::SrcAlphaSaturate) == VK_BLEND_FACTOR_SRC_ALPHA_SATURATE);
static_assert(Raw(BlendFactor::Src1Color) == VK_BLEND_FACTOR_SRC1_COLOR);
static_assert(Raw(BlendFactor::OneMinusSrc1Color) == VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR);
static_assert(Raw(BlendFactor::Src1Alpha) == VK_BLEND_FACTOR_SRC1_ALPHA);
static_assert(Raw(BlendFactor::OneMinusSrc1Alpha) == VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA);

// BlendOp == VkBlendOp.
static_assert(Raw(BlendOp::Add) == VK_BLEND_OP_ADD);
static_assert(Raw(BlendOp::Subtract) == VK_BLEND_OP_SUBTRACT);
static_assert(Raw(BlendOp::ReverseSubtract) == VK_BLEND_OP_REVERSE_SUBTRACT);
static_assert(Raw(BlendOp::Min) == VK_BLEND_OP_MIN);
static_assert(Raw(BlendOp::Max) == VK_BLEND_OP_MAX);

static_assert(sizeof(std::uint32_t) == sizeof(VkSampleMask));

constexpr std::uint32_t kOneViewport = 1; // If VR extensions are supported at some point, this will have to be
                                          // customizable in the framebuffer format.
constexpr std::uint32_t kOneScissor = 1;
constexpr std::uint32_t kMinPatchControlPoints = 1;
constexpr std::uint32_t kMaxDynStateCount = 9;
constexpr VkExtent2D kFsrFragmentSize = {4, 4};
constexpr std::size_t kFsrPipelineCombiner = 0;
constexpr std::size_t kFsrAttachmentCombiner = 1;
constexpr std::uint32_t kOnePipeline = 1;
constexpr std::size_t kOneSpecValue = 1;
constexpr std::size_t kBlendConstantR = 0;
constexpr std::size_t kBlendConstantG = 1;
constexpr std::size_t kBlendConstantB = 2;
constexpr std::size_t kBlendConstantA = 3;

// The re-spirv specialization of one stage (Godot's block in render_pipeline_create and compute_pipeline_create):
// true when `module` holds a new module with the constants folded in.
bool RespvSpecialize(const respv::Shader &respvShader,
                     std::span<const PipelineSpecializationConstant> specializationConstants,
                     std::vector<respv::SpecConstant> &respvSpecConstants, std::vector<std::uint8_t> &optimizedData) {
    respvSpecConstants.resize(specializationConstants.size());
    for (std::uint32_t j = 0; j < specializationConstants.size(); j++) {
        respvSpecConstants[j].specId = specializationConstants[j].constantId;
        respvSpecConstants[j].values.resize(kOneSpecValue);
        respvSpecConstants[j].values[0] = specializationConstants[j].intValue;
    }

    respv::Options respvOptions;
    if (kRespvDontRemoveDeadCode) {
        respvOptions.removeDeadCode = false;
    }
    return respv::Optimizer::run(respvShader, respvSpecConstants.data(), respvSpecConstants.size(), optimizedData,
                                 respvOptions);
}

std::string SpecConstantsText(std::span<const PipelineSpecializationConstant> specializationConstants) {
    std::string specConstants;
    for (std::uint32_t j = 0; j < specializationConstants.size(); j++) {
        specConstants +=
            std::format("{}: {}", specializationConstants[j].constantId, specializationConstants[j].intValue);
        if (j < specializationConstants.size() - 1) {
            specConstants += ", ";
        }
    }
    return specConstants;
}
} // namespace

DriverPipelineId VulkanDriver::RenderPipelineCreate(
    DriverShaderId shader, DriverVertexFormatId vertexFormat, PrimitiveTopology renderPrimitive,
    PipelineRasterizationState rasterizationState, PipelineMultisampleState multisampleState,
    PipelineDepthStencilState depthStencilState, PipelineColorBlendState blendState,
    std::span<const std::int32_t> colorAttachments, PipelineDynamicState dynamicState, DriverRenderPassId renderPassId,
    std::uint32_t renderSubpass, std::span<const PipelineSpecializationConstant> specializationConstants) {
    // Vertex.
    const VkPipelineVertexInputStateCreateInfo *vertexInputStateCreateInfo = nullptr;
    VkPipelineVertexInputStateCreateInfo nullVertexInputState = {};
    if (vertexFormat.id) {
        const VertexFormatInfo *vfInfo = As<const VertexFormatInfo>(vertexFormat.id);
        vertexInputStateCreateInfo = &vfInfo->vkCreateInfo;
    } else {
        nullVertexInputState.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertexInputStateCreateInfo = &nullVertexInputState;
    }

    // Input assembly.
    VkPipelineInputAssemblyStateCreateInfo inputAssemblyCreateInfo = {};
    inputAssemblyCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssemblyCreateInfo.topology = kRdToVkPrimitive[Raw(renderPrimitive)];
    inputAssemblyCreateInfo.primitiveRestartEnable =
        (renderPrimitive == PrimitiveTopology::TriangleStripWithRestartIndex);

    // Tessellation.
    VkPipelineTessellationStateCreateInfo tessellationCreateInfo = {};
    tessellationCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO;
    if (m_PhysicalDeviceProperties.limits.maxTessellationPatchSize > 0 &&
        (rasterizationState.patchControlPoints < kMinPatchControlPoints ||
         rasterizationState.patchControlPoints > m_PhysicalDeviceProperties.limits.maxTessellationPatchSize)) {
        RUNIC_LOG_ERROR(
            "RUNIC: vulkan: Invalid Vulkan tessellation patch control point count: {}. It must be between 1 and {}.",
            rasterizationState.patchControlPoints, m_PhysicalDeviceProperties.limits.maxTessellationPatchSize);
        return DriverPipelineId();
    }
    tessellationCreateInfo.patchControlPoints = rasterizationState.patchControlPoints;

    // Viewport.
    VkPipelineViewportStateCreateInfo viewportStateCreateInfo = {};
    viewportStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportStateCreateInfo.viewportCount = kOneViewport;
    viewportStateCreateInfo.scissorCount = kOneScissor;

    // Rasterization.
    VkPipelineRasterizationStateCreateInfo rasterizationStateCreateInfo = {};
    rasterizationStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizationStateCreateInfo.depthClampEnable = rasterizationState.enableDepthClamp;
    rasterizationStateCreateInfo.rasterizerDiscardEnable = rasterizationState.discardPrimitives;
    rasterizationStateCreateInfo.polygonMode =
        rasterizationState.wireframe ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    rasterizationStateCreateInfo.cullMode = static_cast<VkCullModeFlags>(rasterizationState.cullMode);
    rasterizationStateCreateInfo.frontFace =
        (rasterizationState.frontFace == FrontFace::Clockwise ? VK_FRONT_FACE_CLOCKWISE
                                                              : VK_FRONT_FACE_COUNTER_CLOCKWISE);
    rasterizationStateCreateInfo.depthBiasEnable = rasterizationState.depthBiasEnabled;
    rasterizationStateCreateInfo.depthBiasConstantFactor = rasterizationState.depthBiasConstantFactor;
    rasterizationStateCreateInfo.depthBiasClamp = rasterizationState.depthBiasClamp;
    rasterizationStateCreateInfo.depthBiasSlopeFactor = rasterizationState.depthBiasSlopeFactor;
    rasterizationStateCreateInfo.lineWidth = rasterizationState.lineWidth;

    // Multisample.
    VkPipelineMultisampleStateCreateInfo multisampleStateCreateInfo = {};
    multisampleStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampleStateCreateInfo.rasterizationSamples = EnsureSupportedSampleCount(multisampleState.sampleCount);
    multisampleStateCreateInfo.sampleShadingEnable = multisampleState.enableSampleShading;
    multisampleStateCreateInfo.minSampleShading = multisampleState.minSampleShading;
    if (!multisampleState.sampleMask.empty()) {
        multisampleStateCreateInfo.pSampleMask = multisampleState.sampleMask.data();
    } else {
        multisampleStateCreateInfo.pSampleMask = nullptr;
    }
    multisampleStateCreateInfo.alphaToCoverageEnable = multisampleState.enableAlphaToCoverage;
    multisampleStateCreateInfo.alphaToOneEnable = multisampleState.enableAlphaToOne;

    // Depth stencil.

    VkPipelineDepthStencilStateCreateInfo depthStencilStateCreateInfo = {};
    depthStencilStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencilStateCreateInfo.depthTestEnable = depthStencilState.enableDepthTest;
    depthStencilStateCreateInfo.depthWriteEnable = depthStencilState.enableDepthWrite;
    depthStencilStateCreateInfo.depthCompareOp = static_cast<VkCompareOp>(depthStencilState.depthCompareOperator);
    depthStencilStateCreateInfo.depthBoundsTestEnable = depthStencilState.enableDepthRange;
    depthStencilStateCreateInfo.stencilTestEnable = depthStencilState.enableStencil;

    depthStencilStateCreateInfo.front.failOp = static_cast<VkStencilOp>(depthStencilState.frontOp.fail);
    depthStencilStateCreateInfo.front.passOp = static_cast<VkStencilOp>(depthStencilState.frontOp.pass);
    depthStencilStateCreateInfo.front.depthFailOp = static_cast<VkStencilOp>(depthStencilState.frontOp.depthFail);
    depthStencilStateCreateInfo.front.compareOp = static_cast<VkCompareOp>(depthStencilState.frontOp.compare);
    depthStencilStateCreateInfo.front.compareMask = depthStencilState.frontOp.compareMask;
    depthStencilStateCreateInfo.front.writeMask = depthStencilState.frontOp.writeMask;
    depthStencilStateCreateInfo.front.reference = depthStencilState.frontOp.reference;

    depthStencilStateCreateInfo.back.failOp = static_cast<VkStencilOp>(depthStencilState.backOp.fail);
    depthStencilStateCreateInfo.back.passOp = static_cast<VkStencilOp>(depthStencilState.backOp.pass);
    depthStencilStateCreateInfo.back.depthFailOp = static_cast<VkStencilOp>(depthStencilState.backOp.depthFail);
    depthStencilStateCreateInfo.back.compareOp = static_cast<VkCompareOp>(depthStencilState.backOp.compare);
    depthStencilStateCreateInfo.back.compareMask = depthStencilState.backOp.compareMask;
    depthStencilStateCreateInfo.back.writeMask = depthStencilState.backOp.writeMask;
    depthStencilStateCreateInfo.back.reference = depthStencilState.backOp.reference;

    depthStencilStateCreateInfo.minDepthBounds = depthStencilState.depthRangeMin;
    depthStencilStateCreateInfo.maxDepthBounds = depthStencilState.depthRangeMax;

    // Blend state.

    VkPipelineColorBlendStateCreateInfo colorBlendStateCreateInfo = {};
    colorBlendStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlendStateCreateInfo.logicOpEnable = blendState.enableLogicOp;
    colorBlendStateCreateInfo.logicOp = static_cast<VkLogicOp>(blendState.logicOp);

    std::vector<VkPipelineColorBlendAttachmentState> vkAttachmentStates(colorAttachments.size());
    {
        for (std::uint32_t i = 0; i < colorAttachments.size(); i++) {
            vkAttachmentStates[i] = {};
            if (colorAttachments[i] != kAttachmentUnused) {
                const PipelineColorBlendState::Attachment &attachment = blendState.attachments[i];
                vkAttachmentStates[i].blendEnable = attachment.enableBlend;

                vkAttachmentStates[i].srcColorBlendFactor = static_cast<VkBlendFactor>(attachment.srcColorBlendFactor);
                vkAttachmentStates[i].dstColorBlendFactor = static_cast<VkBlendFactor>(attachment.dstColorBlendFactor);
                vkAttachmentStates[i].colorBlendOp = static_cast<VkBlendOp>(attachment.colorBlendOp);

                vkAttachmentStates[i].srcAlphaBlendFactor = static_cast<VkBlendFactor>(attachment.srcAlphaBlendFactor);
                vkAttachmentStates[i].dstAlphaBlendFactor = static_cast<VkBlendFactor>(attachment.dstAlphaBlendFactor);
                vkAttachmentStates[i].alphaBlendOp = static_cast<VkBlendOp>(attachment.alphaBlendOp);

                if (attachment.writeR) {
                    vkAttachmentStates[i].colorWriteMask |= VK_COLOR_COMPONENT_R_BIT;
                }
                if (attachment.writeG) {
                    vkAttachmentStates[i].colorWriteMask |= VK_COLOR_COMPONENT_G_BIT;
                }
                if (attachment.writeB) {
                    vkAttachmentStates[i].colorWriteMask |= VK_COLOR_COMPONENT_B_BIT;
                }
                if (attachment.writeA) {
                    vkAttachmentStates[i].colorWriteMask |= VK_COLOR_COMPONENT_A_BIT;
                }
            }
        }
    }
    colorBlendStateCreateInfo.attachmentCount = static_cast<std::uint32_t>(colorAttachments.size());
    colorBlendStateCreateInfo.pAttachments = PtrOrNull(vkAttachmentStates);

    colorBlendStateCreateInfo.blendConstants[kBlendConstantR] = blendState.blendConstant.r;
    colorBlendStateCreateInfo.blendConstants[kBlendConstantG] = blendState.blendConstant.g;
    colorBlendStateCreateInfo.blendConstants[kBlendConstantB] = blendState.blendConstant.b;
    colorBlendStateCreateInfo.blendConstants[kBlendConstantA] = blendState.blendConstant.a;

    // Dynamic state.

    VkPipelineDynamicStateCreateInfo dynamicStateCreateInfo = {};
    dynamicStateCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;

    std::array<VkDynamicState, kMaxDynStateCount> vkDynamicStates = {};
    std::uint32_t vkDynamicStatesCount = 0;

    vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_VIEWPORT; // Viewport and scissor are always dynamic.
    vkDynamicStatesCount++;
    vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_SCISSOR;
    vkDynamicStatesCount++;
    if (HasAll(dynamicState, PipelineDynamicState::LineWidth)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_LINE_WIDTH;
        vkDynamicStatesCount++;
    }
    if (HasAll(dynamicState, PipelineDynamicState::DepthBias)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_DEPTH_BIAS;
        vkDynamicStatesCount++;
    }
    if (HasAll(dynamicState, PipelineDynamicState::BlendConstants)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_BLEND_CONSTANTS;
        vkDynamicStatesCount++;
    }
    if (HasAll(dynamicState, PipelineDynamicState::DepthBounds)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_DEPTH_BOUNDS;
        vkDynamicStatesCount++;
    }
    if (HasAll(dynamicState, PipelineDynamicState::StencilCompareMask)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK;
        vkDynamicStatesCount++;
    }
    if (HasAll(dynamicState, PipelineDynamicState::StencilWriteMask)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_STENCIL_WRITE_MASK;
        vkDynamicStatesCount++;
    }
    if (HasAll(dynamicState, PipelineDynamicState::StencilReference)) {
        vkDynamicStates[vkDynamicStatesCount] = VK_DYNAMIC_STATE_STENCIL_REFERENCE;
        vkDynamicStatesCount++;
    }
    RUNIC_ASSERT(vkDynamicStatesCount <= kMaxDynStateCount);

    dynamicStateCreateInfo.dynamicStateCount = vkDynamicStatesCount;
    dynamicStateCreateInfo.pDynamicStates = vkDynamicStates.data();

    void *graphicsPipelineNextptr = nullptr;

    VkPipelineFragmentShadingRateStateCreateInfoKHR fsrCreateInfo = {};
    if (m_FsrCapabilities.attachmentSupported) {
        // Fragment shading rate.
        // If FSR is used, this defines how the different FSR types are combined.
        // combinerOps[0] decides how we use the output of pipeline and primitive (drawcall) FSR.
        // combinerOps[1] decides how we use the output of combinerOps[0] and our attachment FSR.

        fsrCreateInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_FRAGMENT_SHADING_RATE_STATE_CREATE_INFO_KHR;
        fsrCreateInfo.fragmentSize = kFsrFragmentSize;
        // We don't use pipeline/primitive FSR so this really doesn't matter.
        fsrCreateInfo.combinerOps[kFsrPipelineCombiner] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_KEEP_KHR;
        // Always use the outcome of attachment FSR if enabled.
        fsrCreateInfo.combinerOps[kFsrAttachmentCombiner] = VK_FRAGMENT_SHADING_RATE_COMBINER_OP_REPLACE_KHR;

        graphicsPipelineNextptr = &fsrCreateInfo;
    }

    // Finally, pipeline create info.

    const ShaderInfo *shaderInfo = As<const ShaderInfo>(shader.id);

    VkGraphicsPipelineCreateInfo pipelineCreateInfo = {};

    pipelineCreateInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineCreateInfo.pNext = graphicsPipelineNextptr;
    pipelineCreateInfo.stageCount = static_cast<std::uint32_t>(shaderInfo->vkStagesCreateInfo.size());

    if (pipelineCreateInfo.stageCount == 0) {
        RUNIC_LOG_ERROR("RUNIC: vulkan: Can't create Vulkan pipeline without shader module. Make sure shader modules "
                        "are destroyed only after all associated pipelines are created.");
        return DriverPipelineId();
    }
    std::vector<VkPipelineShaderStageCreateInfo> vkPipelineStages(shaderInfo->vkStagesCreateInfo.size());

    thread_local std::vector<std::uint8_t> tRespvOptimizedData;
    thread_local std::vector<respv::SpecConstant> tRespvSpecConstants;
    thread_local std::vector<VkShaderModule> tRespvShaderModules;
    thread_local std::vector<VkSpecializationMapEntry> tSpecializationEntries;

    tRespvShaderModules.clear();
    tSpecializationEntries.clear();

    // Godot's ALLOCA_SINGLE(VkSpecializationInfo), one per stage.
    std::vector<VkSpecializationInfo> specializationInfos(shaderInfo->vkStagesCreateInfo.size());

    for (std::uint32_t i = 0; i < shaderInfo->vkStagesCreateInfo.size(); i++) {
        vkPipelineStages[i] = shaderInfo->vkStagesCreateInfo[i];

        if (!specializationConstants.empty()) {
            bool usePipelineSpecConstants = true;
            if ((i < shaderInfo->respvStageShaders.size()) && !shaderInfo->respvStageShaders[i].empty()) {
                // Attempt to optimize the shader using re-spirv before relying on the driver.
                if (RespvSpecialize(shaderInfo->respvStageShaders[i], specializationConstants, tRespvSpecConstants,
                                    tRespvOptimizedData)) {
                    if (kRespvVerbose) {
                        RUNIC_LOG_INFO(
                            "RUNIC: vulkan: re-spirv transformed the shader from {} bytes to {} bytes "
                            "with constants {} ({}).",
                            shaderInfo->respvStageShaders[i].inlinedSpirvWords.size() * sizeof(std::uint32_t),
                            tRespvOptimizedData.size(), SpecConstantsText(specializationConstants), shader.id);
                    }

                    // Create the shader module with the optimized output.
                    VkShaderModule shaderModule = VK_NULL_HANDLE;
                    VkShaderModuleCreateInfo shaderModuleCreateInfo = {};
                    shaderModuleCreateInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
                    shaderModuleCreateInfo.pCode = reinterpret_cast<const std::uint32_t *>(tRespvOptimizedData.data());
                    shaderModuleCreateInfo.codeSize = tRespvOptimizedData.size();

                    VkResult err = VK_SUCCESS;
                    {
                        PowervrRogueShaderCrashWorkaroundLock lock(m_PowervrRogueShaderCrashWorkaroundMutex.get());
                        err = vkCreateShaderModule(m_VkDevice, &shaderModuleCreateInfo,
                                                   VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SHADER_MODULE),
                                                   &shaderModule);
                    }

                    if (err == VK_SUCCESS) {
                        // Replace the module used in the creation info.
                        vkPipelineStages[i].module = shaderModule;
                        tRespvShaderModules.push_back(shaderModule);
                        usePipelineSpecConstants = false;
                    }
                } else if (kRespvVerbose) {
                    RUNIC_LOG_INFO("RUNIC: vulkan: re-spirv failed to optimize the shader.");
                }
            }

            if (usePipelineSpecConstants) {
                // Use specialization constants through the driver.
                if (tSpecializationEntries.empty()) {
                    tSpecializationEntries.resize(specializationConstants.size());
                    for (std::uint32_t j = 0; j < specializationConstants.size(); j++) {
                        tSpecializationEntries[j] = {};
                        tSpecializationEntries[j].constantID = specializationConstants[j].constantId;
                        tSpecializationEntries[j].offset = static_cast<std::uint32_t>(
                            reinterpret_cast<const char *>(&specializationConstants[j].intValue) -
                            reinterpret_cast<const char *>(specializationConstants.data()));
                        tSpecializationEntries[j].size = sizeof(std::uint32_t);
                    }
                }

                VkSpecializationInfo *specializationInfo = &specializationInfos[i];
                *specializationInfo = {};
                specializationInfo->dataSize = specializationConstants.size() * sizeof(PipelineSpecializationConstant);
                specializationInfo->pData = specializationConstants.data();
                specializationInfo->mapEntryCount = static_cast<std::uint32_t>(tSpecializationEntries.size());
                specializationInfo->pMapEntries = tSpecializationEntries.data();

                vkPipelineStages[i].pSpecializationInfo = specializationInfo;
            }
        }
    }

    const RenderPassInfo *renderPass = As<const RenderPassInfo>(renderPassId.id);
    pipelineCreateInfo.pStages = vkPipelineStages.data();
    pipelineCreateInfo.pVertexInputState = vertexInputStateCreateInfo;
    pipelineCreateInfo.pInputAssemblyState = &inputAssemblyCreateInfo;
    pipelineCreateInfo.pTessellationState = &tessellationCreateInfo;
    pipelineCreateInfo.pViewportState = &viewportStateCreateInfo;
    pipelineCreateInfo.pRasterizationState = &rasterizationStateCreateInfo;
    pipelineCreateInfo.pMultisampleState = &multisampleStateCreateInfo;
    pipelineCreateInfo.pDepthStencilState = &depthStencilStateCreateInfo;
    pipelineCreateInfo.pColorBlendState = &colorBlendStateCreateInfo;
    pipelineCreateInfo.pDynamicState = &dynamicStateCreateInfo;
    pipelineCreateInfo.layout = shaderInfo->vkPipelineLayout;
    pipelineCreateInfo.renderPass = renderPass->vkRenderPass;
    pipelineCreateInfo.subpass = renderSubpass;

    VkPipeline vkPipeline = VK_NULL_HANDLE;

    VkResult err = VK_SUCCESS;
    {
        PowervrRogueShaderCrashWorkaroundLock lock(m_PowervrRogueShaderCrashWorkaroundMutex.get());
        err = vkCreateGraphicsPipelines(m_VkDevice, m_PipelinesCache.vkCache, kOnePipeline, &pipelineCreateInfo,
                                        VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_PIPELINE), &vkPipeline);
    }

    // Destroy any modules created temporarily by re-spirv (Godot leaks them on the two early returns below).
    auto destroyRespvModules = [&]() {
        for (VkShaderModule vkModule : tRespvShaderModules) {
            vkDestroyShaderModule(m_VkDevice, vkModule,
                                  VulkanContext::GetAllocationCallbacks(VK_OBJECT_TYPE_SHADER_MODULE));
        }
    };

    // Don't print error for VK_ERROR_UNKNOWN on Adreno 660.
    if (err == VK_ERROR_UNKNOWN && m_DriverWorkarounds.dontPrintOnRenderPipelineCreationFailure) [[unlikely]] {
        destroyRespvModules();
        return DriverPipelineId();
    }

    if (err != VK_SUCCESS) {
        destroyRespvModules();
        RUNIC_LOG_ERROR("RUNIC: vulkan: couldn't create Vulkan graphics pipelines (VkResult error {})", Raw(err));
        return DriverPipelineId();
    }

    destroyRespvModules();

    return DriverPipelineId{HandleId(vkPipeline)};
}
