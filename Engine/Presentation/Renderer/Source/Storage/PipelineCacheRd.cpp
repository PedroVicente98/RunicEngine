/**************************************************************************/
/*  pipeline_cache_rd.cpp                                                 */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/pipeline_cache_rd.cpp; rewritten in Runic types.

#include "Storage/PipelineCacheRd.hpp"

#include "Device/ErrorChecks.hpp"

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "pipeline cache";

} // namespace

RenderPipelineId PipelineCacheRd::GenerateVersion(VertexFormatId vertexFormatId,
                                                  FramebufferFormatId framebufferFormatId, bool wireframe,
                                                  std::uint32_t renderPass, std::uint32_t boolSpecializations) {
    PipelineMultisampleState multisampleStateVersion = m_MultisampleState;
    multisampleStateVersion.sampleCount = m_Device->FramebufferFormatGetTextureSamples(framebufferFormatId, renderPass);

    PipelineRasterizationState rasterStateVersion = m_RasterizationState;
    rasterStateVersion.wireframe = wireframe;

    std::vector<PipelineSpecializationConstant> specializationConstants = m_BaseSpecializationConstants;

    std::uint32_t boolIndex = 0;
    std::uint32_t remaining = boolSpecializations;
    while (remaining) {
        PipelineSpecializationConstant sc;
        sc.intValue = (remaining & (1u << boolIndex)) != 0; // Godot's bool_value
        sc.constantId = boolIndex;
        sc.type = SpecializationConstantType::Bool;
        specializationConstants.push_back(sc);
        remaining &= ~(1u << boolIndex);
        boolIndex++;
    }

    const RenderPipelineId pipeline = m_Device->RenderPipelineCreate(
        m_Shader, framebufferFormatId, vertexFormatId, m_RenderPrimitive, rasterStateVersion, multisampleStateVersion,
        m_DepthStencilState, m_BlendState, m_DynamicStateFlags, renderPass, specializationConstants);
    RUNIC_ERR_FAIL_COND_V(pipeline.IsNull(), RenderPipelineId());

    Version version;
    version.framebufferId = framebufferFormatId;
    version.vertexId = vertexFormatId;
    version.wireframe = wireframe;
    version.pipeline = pipeline;
    version.renderPass = renderPass;
    version.boolSpecializations = boolSpecializations;
    m_Versions.push_back(version);

    return pipeline;
}

void PipelineCacheRd::ClearVersions() {
    // TODO: Clear should probably recompile all the variants already compiled instead to avoid stalls? Needs
    // discussion.
    if (!m_Versions.empty()) {
        for (const Version &version : m_Versions) {
            // shader may be gone, so this may not be valid
            if (m_Device->RenderPipelineIsValid(version.pipeline)) {
                m_Device->FreeRid(version.pipeline);
            }
        }

        m_Versions.clear();
        m_Versions.shrink_to_fit(); // Godot's memfree
    }
}

void PipelineCacheRd::ReportUnusedShaderVariant() {
    RUNIC_ERR_PRINT("Attempted to use an unused shader variant (shader is null),");
}

void PipelineCacheRd::ReportNoShader() { RUNIC_ERR_PRINT("Condition \"shader.is_null()\" is true. Returning: 0"); }

void PipelineCacheRd::Setup(RenderingDevice &device, ShaderId shader, PrimitiveTopology primitive,
                            const PipelineRasterizationState &rasterizationState, PipelineMultisampleState multisample,
                            const PipelineDepthStencilState &depthStencilState,
                            const PipelineColorBlendState &blendState, PipelineDynamicState dynamicStateFlags,
                            const std::vector<PipelineSpecializationConstant> &baseSpecializationConstants) {
    RUNIC_ERR_FAIL_COND(shader.IsNull());
    ClearVersions(); // reads the device only for versions it made
    m_Device = &device;
    m_Shader = shader;
    m_RenderPrimitive = primitive;
    m_RasterizationState = rasterizationState;
    m_MultisampleState = multisample;
    m_DepthStencilState = depthStencilState;
    m_BlendState = blendState;
    m_DynamicStateFlags = dynamicStateFlags;
    m_BaseSpecializationConstants = baseSpecializationConstants;
}

void PipelineCacheRd::UpdateSpecializationConstants(
    const std::vector<PipelineSpecializationConstant> &baseSpecializationConstants) {
    m_BaseSpecializationConstants = baseSpecializationConstants;
    ClearVersions();
}

void PipelineCacheRd::UpdateShader(ShaderId shader) {
    RUNIC_ERR_FAIL_COND(shader.IsNull());
    ClearVersions();
    // Godot's setup call passes no specialization constants, so the base ones are dropped (kept, P40).
    Setup(*m_Device, shader, m_RenderPrimitive, m_RasterizationState, m_MultisampleState, m_DepthStencilState,
          m_BlendState, m_DynamicStateFlags);
}

void PipelineCacheRd::Clear() {
    ClearVersions();
    m_Shader = ShaderId(); // clear shader
}

PipelineCacheRd::~PipelineCacheRd() { ClearVersions(); }

} // namespace Runic::Renderer::Detail
