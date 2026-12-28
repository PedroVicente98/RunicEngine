/**************************************************************************/
/*  rendering_shader_container_vulkan.cpp                                 */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), drivers/vulkan/rendering_shader_container_vulkan.cpp; rewritten in Runic types.

#include "Drivers/Vulkan/VulkanShaderContainer.hpp"

#include "Log.hpp"

#include <smolv.h>

#include <cstring>

namespace Runic::Renderer::Detail {

namespace {
constexpr std::uint32_t kVulkanContainerFormat = 0x43565053;
constexpr std::uint32_t kNotCompressed = 0;
} // namespace

std::uint32_t VulkanShaderContainer::Format() const { return kVulkanContainerFormat; }

std::uint32_t VulkanShaderContainer::FormatVersion() const { return kFormatVersion; }

bool VulkanShaderContainer::SetCodeFromSpirvStages(const ReflectShader &shader) {
    const std::vector<ReflectShaderStage> &spirv = shader.shaderStages;

    std::vector<std::uint8_t> codeBytes;
    shaders.resize(spirv.size());
    for (std::size_t i = 0; i < spirv.size(); i++) {
        Shader &out = shaders[i];
        if (debugInfoEnabled) {
            // The SPIR-V as it is, when the debug information must stay.
            out.codeCompressedBytes = spirv[i].SpirvData();
            out.codeCompressionFlags = kNotCompressed;
            out.codeDecompressedSize = 0;
        } else {
            // Encode into smol-v.
            const std::vector<std::uint8_t> &code = spirv[i].SpirvData();
            smolv::ByteArray smolvBytes;
            const bool smolvEncoded =
                smolv::Encode(code.data(), code.size(), smolvBytes, smolv::kEncodeFlagStripDebugInfo);
            if (!smolvEncoded) {
                RUNIC_LOG_ERROR("RUNIC: renderer: Failed to compress SPIR-V into smolv.");
                return false;
            }

            codeBytes.assign(smolvBytes.begin(), smolvBytes.end());

            // Compress.
            std::uint32_t compressedSize = 0;
            out.codeDecompressedSize = static_cast<std::uint32_t>(codeBytes.size());
            out.codeCompressedBytes.resize(codeBytes.size());

            const bool compressed =
                CompressCode(codeBytes.data(), static_cast<std::uint32_t>(codeBytes.size()),
                             out.codeCompressedBytes.data(), &compressedSize, &out.codeCompressionFlags);
            if (!compressed) {
                RUNIC_LOG_ERROR("RUNIC: renderer: Failed to compress native code to native for SPIR-V #{}.", i);
                return false;
            }

            out.codeCompressedBytes.resize(compressedSize);

            // It uses smol-v.
            out.codeCompressionFlags |= kCompressionFlagSmolv;
        }

        out.shaderStage = spirv[i].shaderStage;
    }

    return true;
}

VulkanShaderContainer::VulkanShaderContainer(bool debugInfo) : debugInfoEnabled(debugInfo) {}

std::unique_ptr<ShaderContainer> VulkanShaderContainerFormat::CreateContainer() const {
    return std::make_unique<VulkanShaderContainer>(m_DebugInfoEnabled);
}

ShaderLanguageVersion VulkanShaderContainerFormat::GetShaderLanguageVersion() const {
    return ShaderLanguageVersion::Vulkan11;
}

ShaderSpirvVersion VulkanShaderContainerFormat::GetShaderSpirvVersion(ShaderStage stage) const {
    if (stage >= ShaderStage::Raygen && stage <= ShaderStage::Intersection) {
        return ShaderSpirvVersion::Spirv14;
    } else {
        return ShaderSpirvVersion::Spirv13;
    }
}

void VulkanShaderContainerFormat::SetDebugInfoEnabled(bool debugInfoEnabled) { m_DebugInfoEnabled = debugInfoEnabled; }

bool VulkanShaderContainerFormat::GetDebugInfoEnabled() const { return m_DebugInfoEnabled; }

} // namespace Runic::Renderer::Detail
