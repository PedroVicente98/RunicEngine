#pragma once
/**************************************************************************/
/*  material_storage.cpp                                                  */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), servers/rendering/renderer_rd/storage_rd/material_storage.cpp; rewritten in Runic types.
// Godot's MaterialStorage for the scene renderer (REN-3): the default samplers (every filter and repeat pair, what the
// scene shader's SAMPLER_* bindings take), a material's uniform buffer in std140 (its parameters, else the uniform
// defaults, else Godot's zero values) and its textures (a parameter, else the default the uniform's hint names), and
// the global shader uniform buffer (empty in Stage A: global uniforms arrive with REN-6).

#include "RenderDevice.hpp"
#include "SceneTypes.hpp"
#include "Shaders/ShaderCompiler.hpp"
#include "Shaders/ShaderLanguage.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Runic::Renderer::Detail {

class TextureStorage;

class MaterialStorage {
  public:
    // RenderingServer's CanvasItemTextureFilter and CanvasItemTextureRepeat (DEFAULT is not a sampler).
    enum TextureFilter : std::uint8_t {
        FILTER_DEFAULT,
        FILTER_NEAREST,
        FILTER_LINEAR,
        FILTER_NEAREST_WITH_MIPMAPS,
        FILTER_LINEAR_WITH_MIPMAPS,
        FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC,
        FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC,
        FILTER_MAX
    };
    enum TextureRepeat : std::uint8_t { REPEAT_DEFAULT, REPEAT_DISABLED, REPEAT_ENABLED, REPEAT_MIRROR, REPEAT_MAX };

    struct Samplers {
        std::array<std::array<SamplerId, REPEAT_MAX>, FILTER_MAX> ids{};
        SamplerId Get(TextureFilter filter, TextureRepeat repeat) const { return ids[filter][repeat]; }
        // append_uniforms: the twelve SAMPLER_* bindings from firstBinding (clamp, then repeat).
        void AppendUniforms(std::vector<Uniform> &uniforms, std::uint32_t firstBinding) const;
    };

    using Uniforms = std::unordered_map<std::string, ShaderLanguage::ShaderNode::Uniform>;
    using Parameters = std::unordered_map<std::string, ShaderValue>;

    explicit MaterialStorage(RenderDevice &device);
    ~MaterialStorage();
    MaterialStorage(const MaterialStorage &) = delete;
    MaterialStorage &operator=(const MaterialStorage &) = delete;

    bool Initialize(); // the default samplers and the global uniform buffer
    const Samplers &DefaultSamplers() const { return m_Samplers; }
    BufferId GlobalShaderUniformBuffer() const { return m_GlobalShaderUniforms; }

    // Whether value suits a uniform of this declaration (a float for a float, a texture for a
    // sampler2D...). Arrays, bvecs, ivecs, uvecs and the other sampler types take no parameter in
    // Stage A.
    static bool ParameterFits(const ShaderLanguage::ShaderNode::Uniform &uniform, const ShaderValue &value);

    // MaterialData::update_uniform_buffer: every buffer uniform's bytes at its offset.
    static void FillUniformBuffer(const Uniforms &uniforms, const std::vector<std::uint32_t> &offsets,
                                  const Parameters &parameters, std::vector<std::byte> &buffer);

    // MaterialData::update_textures: each texture uniform's texture, in the order the compiler gave
    // them, one list per uniform (its array's elements; a parameter, else the hint's default; the
    // sRGB view for source_color).
    static std::vector<std::vector<TextureId>>
    UniformTextures(const std::vector<ShaderCompiler::GeneratedCode::Texture> &textures, const Parameters &parameters,
                    const TextureStorage &storage);

  private:
    RenderDevice &m_Device;
    Samplers m_Samplers;
    BufferId m_GlobalShaderUniforms;
};

} // namespace Runic::Renderer::Detail
