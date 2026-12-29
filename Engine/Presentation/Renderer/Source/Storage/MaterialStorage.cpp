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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/renderer_rd/storage_rd/material_storage.cpp; rewritten in Runic types.
#include "Storage/MaterialStorage.hpp"

#include "Scene/SceneMath.hpp"
#include "Storage/TextureStorage.hpp"

#include <cstring>
#include <variant>

namespace Runic::Renderer::Detail {

namespace {

// GPU debug names (tools such as RenderDoc show them).
constexpr const char *kDefaultSamplerName = "default sampler";
constexpr const char *kGlobalShaderUniformsName = "global shader uniforms";

using SL = ShaderLanguage;
using UniformNode = ShaderLanguage::ShaderNode::Uniform;

constexpr float kDefaultMipmapBias = 0.0f;
constexpr int kDefaultAnisotropyLevel = 2; // rendering/textures/default_filters/anisotropic_filtering_level: 4x
constexpr float kNoMipmaps = 0.0f;         // a filter without mipmaps reads the first level only
constexpr std::uint64_t kGlobalShaderUniformBytes = 16; // one vec4: Stage A has no global uniforms
constexpr std::size_t kWordBytes = 4;
constexpr std::size_t kVec4Words = 4;
constexpr std::uint32_t kTrue = 1;
constexpr std::uint32_t kFalse = 0;

// A uniform's value as 32-bit words in the order GLSL lists its components (matrix columns first).
using Words = std::vector<std::uint32_t>;

std::uint32_t FloatWord(float value) {
    std::uint32_t word = 0;
    std::memcpy(&word, &value, kWordBytes);
    return word;
}

float WordFloat(std::uint32_t word) {
    float value = 0.0f;
    std::memcpy(&value, &word, kWordBytes);
    return value;
}

bool IsColorType(SL::DataType type) { return type == SL::TYPE_VEC3 || type == SL::TYPE_VEC4; }

// _fill_std140_ubo_value and _fill_std140_variant_ubo_value: words to the buffer in std140, a matrix's
// columns each padded to a vec4; a source_color vec3 or vec4 converted from sRGB.
void WriteStd140(SL::DataType type, Words words, bool linearColor, std::byte *data) {
    if (linearColor && IsColorType(type)) {
        constexpr std::size_t kColorChannels = 3;
        for (std::size_t c = 0; c < kColorChannels && c < words.size(); c++) {
            words[c] = FloatWord(SrgbToLinear(WordFloat(words[c])));
        }
    }
    std::size_t columns = 1;
    std::size_t rows = words.size();
    switch (type) {
    case SL::TYPE_MAT2:
        columns = rows = 2;
        break;
    case SL::TYPE_MAT3:
        columns = rows = 3;
        break;
    case SL::TYPE_MAT4:
        columns = rows = 4;
        break;
    default:
        break;
    }
    for (std::size_t c = 0; c < columns; c++) {
        for (std::size_t r = 0; r < rows && c * rows + r < words.size(); r++) {
            const std::size_t at = columns == 1 ? r : c * kVec4Words + r;
            std::memcpy(data + at * kWordBytes, &words[c * rows + r], kWordBytes);
        }
    }
}

// What a uniform holds when nothing sets it (update_uniform_buffer's zero branch): black with alpha 1
// for a color, the identity for a matrix, zeros otherwise.
Words EmptyWords(const UniformNode &uniform) {
    const std::uint32_t count = SL::GetDatatypeComponentCount(uniform.type);
    Words words(count, kFalse);
    if (IsColorType(uniform.type) && (uniform.hint == UniformNode::HINT_SOURCE_COLOR ||
                                      uniform.hint == UniformNode::HINT_COLOR_CONVERSION_DISABLED)) {
        if (uniform.type == SL::TYPE_VEC4) {
            constexpr std::size_t kAlpha = 3;
            words[kAlpha] = FloatWord(1.0f);
        }
    }
    std::size_t size = 0;
    switch (uniform.type) {
    case SL::TYPE_MAT2:
        size = 2;
        break;
    case SL::TYPE_MAT3:
        size = 3;
        break;
    case SL::TYPE_MAT4:
        size = 4;
        break;
    default:
        break;
    }
    for (std::size_t i = 0; i < size; i++) {
        words[i * size + i] = FloatWord(1.0f);
    }
    return words;
}

Words DefaultWords(const UniformNode &uniform) {
    Words words;
    for (const SL::Scalar &scalar : uniform.defaultValue) {
        words.push_back(scalar.uint); // every member of the union is 32 bits; bool is stored 0 or 1
    }
    if (uniform.type == SL::TYPE_BOOL || uniform.type == SL::TYPE_BVEC2 || uniform.type == SL::TYPE_BVEC3 ||
        uniform.type == SL::TYPE_BVEC4) {
        for (std::size_t i = 0; i < words.size(); i++) {
            words[i] = uniform.defaultValue[i].boolean ? kTrue : kFalse;
        }
    }
    return words;
}

Words ParameterWords(const ShaderValue &value) {
    struct Visitor {
        Words operator()(bool v) const { return {v ? kTrue : kFalse}; }
        Words operator()(std::int32_t v) const { return {static_cast<std::uint32_t>(v)}; }
        Words operator()(std::uint32_t v) const { return {v}; }
        Words operator()(float v) const { return {FloatWord(v)}; }
        Words operator()(const Math::Vec2 &v) const { return {FloatWord(v.x), FloatWord(v.y)}; }
        Words operator()(const Math::Vec3 &v) const { return {FloatWord(v.x), FloatWord(v.y), FloatWord(v.z)}; }
        Words operator()(const Math::Vec4 &v) const {
            return {FloatWord(v.x), FloatWord(v.y), FloatWord(v.z), FloatWord(v.w)};
        }
        Words operator()(const Math::Mat4 &m) const {
            Words words;
            for (int c = 0; c < kMatrixSize; c++) {
                for (int r = 0; r < kMatrixSize; r++) {
                    words.push_back(FloatWord(m[c][r]));
                }
            }
            return words;
        }
        Words operator()(Texture2DId) const { return {}; }
    };
    return std::visit(Visitor{}, value);
}

} // namespace

void MaterialStorage::Samplers::AppendUniforms(std::vector<Uniform> &uniforms, std::uint32_t firstBinding) const {
    std::uint32_t binding = firstBinding;
    for (TextureRepeat repeat : {REPEAT_DISABLED, REPEAT_ENABLED}) {
        for (int filter = FILTER_NEAREST; filter < FILTER_MAX; filter++) {
            Uniform uniform;
            uniform.binding = binding++;
            uniform.uniformType = UniformType::Sampler;
            uniform.AppendId(Get(TextureFilter(filter), repeat));
            uniforms.push_back(uniform);
        }
    }
}

MaterialStorage::MaterialStorage(RenderDevice &device) : m_Device(device) {}

MaterialStorage::~MaterialStorage() {
    for (auto &byFilter : m_Samplers.ids) {
        for (SamplerId sampler : byFilter) {
            if (sampler) {
                m_Device.FreeRid(sampler);
            }
        }
    }
    if (m_GlobalShaderUniforms) {
        m_Device.FreeRid(m_GlobalShaderUniforms);
    }
}

// samplers_rd_allocate with the project defaults: no mipmap bias, 4x anisotropy, linear mipmaps.
bool MaterialStorage::Initialize() {
    const float anisotropyMax = float(1 << kDefaultAnisotropyLevel);
    for (int i = FILTER_NEAREST; i < FILTER_MAX; i++) {
        for (int j = REPEAT_DISABLED; j < REPEAT_MAX; j++) {
            SamplerState spec;
            const bool linear =
                i == FILTER_LINEAR || i == FILTER_LINEAR_WITH_MIPMAPS || i == FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC;
            spec.magFilter = spec.minFilter = linear ? SamplerFilter::Linear : SamplerFilter::Nearest;
            if (i == FILTER_NEAREST || i == FILTER_LINEAR) {
                spec.maxLod = kNoMipmaps;
            } else {
                spec.mipFilter = SamplerFilter::Linear;
                spec.lodBias = kDefaultMipmapBias;
            }
            if (i == FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC || i == FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC) {
                spec.useAnisotropy = true;
                spec.anisotropyMax = anisotropyMax;
            }
            const SamplerRepeat repeat = j == REPEAT_ENABLED  ? SamplerRepeat::Repeat
                                         : j == REPEAT_MIRROR ? SamplerRepeat::MirroredRepeat
                                                              : SamplerRepeat::ClampToEdge;
            spec.repeatU = spec.repeatV = spec.repeatW = repeat;
            m_Samplers.ids[i][j] = m_Device.SamplerCreate(spec);
            if (!m_Samplers.ids[i][j]) {
                return false;
            }
            m_Device.SetResourceName(m_Samplers.ids[i][j], kDefaultSamplerName);
        }
    }
    m_GlobalShaderUniforms = m_Device.StorageBufferCreate(kGlobalShaderUniformBytes);
    if (!m_GlobalShaderUniforms) {
        return false;
    }
    m_Device.SetResourceName(m_GlobalShaderUniforms, kGlobalShaderUniformsName);
    return true;
}

bool MaterialStorage::ParameterFits(const UniformNode &uniform, const ShaderValue &value) {
    if (uniform.arraySize > 0) {
        return false;
    }
    switch (uniform.type) {
    case SL::TYPE_BOOL:
        return std::holds_alternative<bool>(value);
    case SL::TYPE_INT:
        return std::holds_alternative<std::int32_t>(value);
    case SL::TYPE_UINT:
        return std::holds_alternative<std::uint32_t>(value);
    case SL::TYPE_FLOAT:
        return std::holds_alternative<float>(value);
    case SL::TYPE_VEC2:
        return std::holds_alternative<Math::Vec2>(value);
    case SL::TYPE_VEC3:
        return std::holds_alternative<Math::Vec3>(value);
    case SL::TYPE_VEC4:
        return std::holds_alternative<Math::Vec4>(value);
    case SL::TYPE_MAT4:
        return std::holds_alternative<Math::Mat4>(value);
    case SL::TYPE_SAMPLER2D:
        return std::holds_alternative<Texture2DId>(value);
    default:
        return false;
    }
}

void MaterialStorage::FillUniformBuffer(const Uniforms &uniforms, const std::vector<std::uint32_t> &offsets,
                                        const Parameters &parameters, std::vector<std::byte> &buffer) {
    for (const auto &[name, uniform] : uniforms) {
        if (uniform.IsTexture() || uniform.scope != UniformNode::SCOPE_LOCAL || uniform.arraySize > 0 ||
            uniform.order < 0 || std::size_t(uniform.order) >= offsets.size()) {
            continue; // textures, instance and global uniforms are not in the buffer; arrays stay zero
        }
        const std::uint32_t offset = offsets[uniform.order];
        const std::size_t size = SL::GetDatatypeSize(uniform.type);
        if (offset + size > buffer.size()) {
            continue;
        }
        std::byte *data = buffer.data() + offset;
        const bool sourceColor = uniform.hint == UniformNode::HINT_SOURCE_COLOR;
        if (const auto found = parameters.find(name); found != parameters.end()) {
            WriteStd140(uniform.type, ParameterWords(found->second), sourceColor, data);
        } else if (!uniform.defaultValue.empty()) {
            WriteStd140(uniform.type, DefaultWords(uniform), sourceColor, data);
        } else {
            WriteStd140(uniform.type, EmptyWords(uniform), sourceColor, data);
        }
    }
}

std::vector<std::vector<TextureId>>
MaterialStorage::UniformTextures(const std::vector<ShaderCompiler::GeneratedCode::Texture> &textures,
                                 const Parameters &parameters, const TextureStorage &storage) {
    std::vector<std::vector<TextureId>> result;
    for (const ShaderCompiler::GeneratedCode::Texture &texture : textures) {
        // get_default_texture_id for the types Stage A takes.
        TextureId fallback = storage.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_WHITE);
        switch (texture.type) {
        case SL::TYPE_SAMPLER2DARRAY:
            fallback = storage.TextureRdGetDefault(texture.hint == UniformNode::HINT_DEFAULT_BLACK
                                                       ? TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_BLACK
                                                       : TextureStorage::DEFAULT_RD_TEXTURE_2D_ARRAY_WHITE);
            break;
        case SL::TYPE_SAMPLER3D:
            fallback = storage.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_3D_WHITE);
            break;
        default:
            switch (texture.hint) {
            case UniformNode::HINT_DEFAULT_BLACK:
                fallback = storage.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_BLACK);
                break;
            case UniformNode::HINT_DEFAULT_TRANSPARENT:
                fallback = storage.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_TRANSPARENT);
                break;
            case UniformNode::HINT_ANISOTROPY:
                fallback = storage.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_ANISO);
                break;
            case UniformNode::HINT_NORMAL:
            case UniformNode::HINT_ROUGHNESS_NORMAL:
                fallback = storage.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_NORMAL);
                break;
            default:
                break;
            }
            break;
        }
        TextureId chosen = fallback;
        if (const auto found = parameters.find(texture.name); found != parameters.end()) {
            if (const Texture2DId *id = std::get_if<Texture2DId>(&found->second)) {
                // Godot's texture_get_rd_texture, which falls back to the texture without an sRGB view.
                if (const TextureId rdTexture =
                        storage.TextureGetRdTexture(Core::Rid::FromUint64(id->value), texture.useColor)) {
                    chosen = rdTexture;
                }
            }
        }
        const int count = texture.arraySize > 0 ? texture.arraySize : 1;
        result.emplace_back(std::size_t(count), chosen);
    }
    return result;
}

} // namespace Runic::Renderer::Detail
