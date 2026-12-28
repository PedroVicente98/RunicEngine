#pragma once
/**************************************************************************/
/*  rendering_shader_container_vulkan.h                                   */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), drivers/vulkan/rendering_shader_container_vulkan.h; rewritten in Runic types.

// The Vulkan driver's shader container: each stage's SPIR-V encoded with smol-v and compressed with Zstandard, or
// as it is when the shaders keep their debug information.

#include "Device/ShaderContainer.hpp"

namespace Runic::Renderer::Detail {

class VulkanShaderContainer : public ShaderContainer {
  public:
    static constexpr std::uint32_t kFormatVersion = 1;

    enum CompressionFlagsVulkan : std::uint32_t {
        kCompressionFlagSmolv = 0x10000,
    };

    bool debugInfoEnabled = false;

  protected:
    std::uint32_t Format() const override;
    std::uint32_t FormatVersion() const override;
    bool SetCodeFromSpirvStages(const ReflectShader &shader) override;

  public:
    explicit VulkanShaderContainer(bool debugInfoEnabled);
};

class VulkanShaderContainerFormat : public ShaderContainerFormat {
  private:
    bool m_DebugInfoEnabled = false;

  public:
    std::unique_ptr<ShaderContainer> CreateContainer() const override;
    ShaderLanguageVersion GetShaderLanguageVersion() const override;
    ShaderSpirvVersion GetShaderSpirvVersion(ShaderStage stage) const override;
    void SetDebugInfoEnabled(bool debugInfoEnabled);
    bool GetDebugInfoEnabled() const;
};

} // namespace Runic::Renderer::Detail
