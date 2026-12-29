#pragma once

/**************************************************************************/
/*  pipeline_cache_rd.h                                                   */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/pipeline_cache_rd.h; rewritten in Runic types.

// Godot's PipelineCacheRD, whole: the render pipelines of one shader and fixed state, one per vertex format,
// framebuffer format, wireframe, render pass and boolean specialization, made on the first request. Godot reaches the
// device through its singleton; here Setup takes it (no globals). Godot's versions array, grown by memrealloc, is a
// std::vector. Godot's DEBUG_ENABLED check of an unused variant runs in every build (D27).

#include "Device/RenderingDevice.hpp"
#include "SpinLock.hpp"

#include <cstdint>
#include <vector>

namespace Runic::Renderer::Detail {

class PipelineCacheRd {
    Core::SpinLock m_SpinLock;

    RenderingDevice *m_Device = nullptr;
    ShaderId m_Shader;

    PrimitiveTopology m_RenderPrimitive = PrimitiveTopology::Points;
    PipelineRasterizationState m_RasterizationState;
    PipelineMultisampleState m_MultisampleState;
    PipelineDepthStencilState m_DepthStencilState;
    PipelineColorBlendState m_BlendState;
    PipelineDynamicState m_DynamicStateFlags = PipelineDynamicState::None;
    std::vector<PipelineSpecializationConstant> m_BaseSpecializationConstants;

    struct Version {
        VertexFormatId vertexId;
        FramebufferFormatId framebufferId;
        std::uint32_t renderPass;
        bool wireframe;
        std::uint32_t boolSpecializations;
        RenderPipelineId pipeline;
    };

    std::vector<Version> m_Versions;

    RenderPipelineId GenerateVersion(VertexFormatId vertexFormatId, FramebufferFormatId framebufferFormatId,
                                     bool wireframe, std::uint32_t renderPass,
                                     std::uint32_t boolSpecializations = kNoBoolSpecializations);
    void ClearVersions();

    // Godot's ERR_FAIL_COND_V_MSG in get_render_pipeline and ERR_FAIL_COND_V in get_vertex_input_mask, which a header
    // function cannot log with the file's error area.
    static void ReportUnusedShaderVariant();
    static void ReportNoShader();

  public:
    // get_render_pipeline's defaults: the first pass, no boolean specialization.
    static constexpr std::uint32_t kNoBoolSpecializations = 0;
    static constexpr std::uint64_t kNoVertexInput = 0;

    void Setup(RenderingDevice &device, ShaderId shader, PrimitiveTopology primitive,
               const PipelineRasterizationState &rasterizationState, PipelineMultisampleState multisample,
               const PipelineDepthStencilState &depthStencilState, const PipelineColorBlendState &blendState,
               PipelineDynamicState dynamicStateFlags = PipelineDynamicState::None,
               const std::vector<PipelineSpecializationConstant> &baseSpecializationConstants =
                   std::vector<PipelineSpecializationConstant>());
    void UpdateSpecializationConstants(const std::vector<PipelineSpecializationConstant> &baseSpecializationConstants);
    void UpdateShader(ShaderId shader);

    RenderPipelineId GetRenderPipeline(VertexFormatId vertexFormatId, FramebufferFormatId framebufferFormatId,
                                       bool wireframe = false, std::uint32_t renderPass = kFirstPass,
                                       std::uint32_t boolSpecializations = kNoBoolSpecializations) {
        if (m_Shader.IsNull()) [[unlikely]] {
            ReportUnusedShaderVariant();
            return RenderPipelineId();
        }

        m_SpinLock.Lock();

        wireframe |= m_RasterizationState.wireframe;

        RenderPipelineId result;
        for (const Version &version : m_Versions) {
            if (version.vertexId == vertexFormatId && version.framebufferId == framebufferFormatId &&
                version.wireframe == wireframe && version.renderPass == renderPass &&
                version.boolSpecializations == boolSpecializations) {
                result = version.pipeline;
                m_SpinLock.Unlock();
                return result;
            }
        }
        result = GenerateVersion(vertexFormatId, framebufferFormatId, wireframe, renderPass, boolSpecializations);
        m_SpinLock.Unlock();
        return result;
    }

    std::uint64_t GetVertexInputMask() {
        if (m_Shader.IsNull()) [[unlikely]] {
            ReportNoShader();
            return kNoVertexInput;
        }
        return m_Device->ShaderGetVertexInputAttributeMask(m_Shader);
    }

    void Clear();

    PipelineCacheRd() = default;
    ~PipelineCacheRd();

    PipelineCacheRd(const PipelineCacheRd &) = delete;
    PipelineCacheRd &operator=(const PipelineCacheRd &) = delete;
};

} // namespace Runic::Renderer::Detail
