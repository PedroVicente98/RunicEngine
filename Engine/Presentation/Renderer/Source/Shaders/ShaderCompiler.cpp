/**************************************************************************/
/*  shader_compiler.cpp                                                   */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/shader_compiler.cpp; rewritten in Runic types.
#include "Shaders/ShaderCompiler.hpp"

#include "Log.hpp"
#include "Shaders/ShaderStrings.hpp"
#include "Shaders/ShaderTypes.hpp"
#include "Storage/MaterialStorage.hpp"
#include <algorithm>
#include <cmath>
#include <format>
#include <string_view>
#include <utility>

namespace Runic::Renderer::Detail {

#define SL ShaderLanguage

namespace {

// The include positions the parser reports when the error is in the shader itself: just its own.
constexpr std::ptrdiff_t kOutsideIncludes = 1;
// The preprocessor's marks around an included file's lines (where it enters and leaves the file).
constexpr std::string_view kIncludeEnterHint = "@@>";
constexpr std::string_view kIncludeExitHint = "@@<";
// The lines Compile prints of a file with an error: the error's, and two on each side of it.
constexpr int kLinesAroundError = 2;
// A file without an error (its error line).
constexpr int kNoErrorLine = -1;
// The indentation level of the shader's top-level code.
constexpr int kTopLevel = 1;

} // namespace

static std::string Mktab(int level) { return Repeat("\t", level); }

static std::string Typestr(SL::DataType inType) {
    std::string type = ShaderLanguage::GetDatatypeName(inType);
    if (!kLowEndRenderer && ShaderLanguage::IsSamplerType(inType)) {
        type = ReplaceAll(type, "sampler",
                            "texture"); // we use textures instead of samplers in Vulkan GLSL
    }
    return type;
}

static int GetDatatypeAlignment(SL::DataType type) {
    switch (type) {
    case SL::TYPE_VOID:
        return 0;
    case SL::TYPE_BOOL:
        return 4;
    case SL::TYPE_BVEC2:
        return 8;
    case SL::TYPE_BVEC3:
        return 16;
    case SL::TYPE_BVEC4:
        return 16;
    case SL::TYPE_INT:
        return 4;
    case SL::TYPE_IVEC2:
        return 8;
    case SL::TYPE_IVEC3:
        return 16;
    case SL::TYPE_IVEC4:
        return 16;
    case SL::TYPE_UINT:
        return 4;
    case SL::TYPE_UVEC2:
        return 8;
    case SL::TYPE_UVEC3:
        return 16;
    case SL::TYPE_UVEC4:
        return 16;
    case SL::TYPE_FLOAT:
        return 4;
    case SL::TYPE_VEC2:
        return 8;
    case SL::TYPE_VEC3:
        return 16;
    case SL::TYPE_VEC4:
        return 16;
    case SL::TYPE_MAT2:
        return 16;
    case SL::TYPE_MAT3:
        return 16;
    case SL::TYPE_MAT4:
        return 16;
    case SL::TYPE_SAMPLER2D:
        return 16;
    case SL::TYPE_ISAMPLER2D:
        return 16;
    case SL::TYPE_USAMPLER2D:
        return 16;
    case SL::TYPE_SAMPLER2DARRAY:
        return 16;
    case SL::TYPE_ISAMPLER2DARRAY:
        return 16;
    case SL::TYPE_USAMPLER2DARRAY:
        return 16;
    case SL::TYPE_SAMPLER3D:
        return 16;
    case SL::TYPE_ISAMPLER3D:
        return 16;
    case SL::TYPE_USAMPLER3D:
        return 16;
    case SL::TYPE_SAMPLERCUBE:
        return 16;
    case SL::TYPE_SAMPLERCUBEARRAY:
        return 16;
    case SL::TYPE_SAMPLEREXT:
        return 16;
    case SL::TYPE_STRUCT:
        return 0;
    case SL::TYPE_MAX: {
        RUNIC_SHADER_FAIL_V(0);
    }
    }

    RUNIC_SHADER_FAIL_V(0);
}

static std::string Interpstr(SL::DataInterpolation interp) {
    switch (interp) {
    case SL::INTERPOLATION_FLAT:
        return "flat ";
    case SL::INTERPOLATION_SMOOTH:
        return "";
    case SL::INTERPOLATION_DEFAULT:
        return "";
    }
    return "";
}

static std::string Prestr(SL::DataPrecision pres, bool forceHighp = false) {
    switch (pres) {
    case SL::PRECISION_LOWP:
        return "lowp ";
    case SL::PRECISION_MEDIUMP:
        return "mediump ";
    case SL::PRECISION_HIGHP:
        return "highp ";
    case SL::PRECISION_DEFAULT:
        return forceHighp ? "highp " : "";
    }
    return "";
}

static std::string Constr(bool isConst) {
    if (isConst) {
        return "const ";
    }
    return "";
}

static std::string Qualstr(SL::ArgumentQualifier qual) {
    switch (qual) {
    case SL::ARGUMENT_QUALIFIER_IN:
        return "";
    case SL::ARGUMENT_QUALIFIER_OUT:
        return "out ";
    case SL::ARGUMENT_QUALIFIER_INOUT:
        return "inout ";
    }
    return "";
}

static std::string Opstr(SL::Operator op) { return SL::GetOperatorText(op); }

static std::string Mkid(const std::string &inId) {
    std::string id = "m_" + ReplaceAll(inId, "__", "_dus_");
    return ReplaceAll(id, "__", "_dus_"); // doubleunderscore is reserved in glsl
}

static std::string f2sp0(float inFloat) {
    std::string num = FloatToString(inFloat);
    if (num.find_first_of(".e") == std::string::npos) {
        num += ".0";
    }
    return num;
}

static std::string GetConstantText(SL::DataType type, const std::vector<SL::Scalar> &values) {
    switch (type) {
    case SL::TYPE_BOOL:
        return values[0].boolean ? "true" : "false";
    case SL::TYPE_BVEC2:
    case SL::TYPE_BVEC3:
    case SL::TYPE_BVEC4: {
        std::string text = "bvec" + std::to_string(type - SL::TYPE_BOOL + 1) + "(";
        for (int i = 0; i < std::ssize(values); i++) {
            if (i > 0) {
                text += ",";
            }

            text += values[i].boolean ? "true" : "false";
        }
        text += ")";
        return text;
    }

    case SL::TYPE_INT:
        return std::to_string(values[0].sint);
    case SL::TYPE_IVEC2:
    case SL::TYPE_IVEC3:
    case SL::TYPE_IVEC4: {
        std::string text = "ivec" + std::to_string(type - SL::TYPE_INT + 1) + "(";
        for (int i = 0; i < std::ssize(values); i++) {
            if (i > 0) {
                text += ",";
            }

            text += std::to_string(values[i].sint);
        }
        text += ")";
        return text;

    } break;
    case SL::TYPE_UINT:
        return std::to_string(values[0].uint) + "u";
    case SL::TYPE_UVEC2:
    case SL::TYPE_UVEC3:
    case SL::TYPE_UVEC4: {
        std::string text = "uvec" + std::to_string(type - SL::TYPE_UINT + 1) + "(";
        for (int i = 0; i < std::ssize(values); i++) {
            if (i > 0) {
                text += ",";
            }

            text += std::to_string(values[i].uint) + "u";
        }
        text += ")";
        return text;
    } break;
    case SL::TYPE_FLOAT:
        return f2sp0(values[0].real);
    case SL::TYPE_VEC2:
    case SL::TYPE_VEC3:
    case SL::TYPE_VEC4: {
        std::string text = "vec" + std::to_string(type - SL::TYPE_FLOAT + 1) + "(";
        for (int i = 0; i < std::ssize(values); i++) {
            if (i > 0) {
                text += ",";
            }

            text += f2sp0(values[i].real);
        }
        text += ")";
        return text;

    } break;
    case SL::TYPE_MAT2:
    case SL::TYPE_MAT3:
    case SL::TYPE_MAT4: {
        std::string text = "mat" + std::to_string(type - SL::TYPE_MAT2 + 2) + "(";
        for (int i = 0; i < std::ssize(values); i++) {
            if (i > 0) {
                text += ",";
            }

            text += f2sp0(values[i].real);
        }
        text += ")";
        return text;

    } break;
    default:
        RUNIC_SHADER_FAIL_V(std::string());
    }
}

std::string ShaderCompiler::GetSamplerName(ShaderLanguage::TextureFilter filter,
                                           ShaderLanguage::TextureRepeat repeat) {
    if (filter == ShaderLanguage::FILTER_DEFAULT) {
        RUNIC_SHADER_FAIL_COND_V(m_Actions.defaultFilter == ShaderLanguage::FILTER_DEFAULT,
                                 std::string());
        filter = m_Actions.defaultFilter;
    }
    if (repeat == ShaderLanguage::REPEAT_DEFAULT) {
        RUNIC_SHADER_FAIL_COND_V(m_Actions.defaultRepeat == ShaderLanguage::REPEAT_DEFAULT,
                                 std::string());
        repeat = m_Actions.defaultRepeat;
    }
    constexpr const char *nameMapping[] = {"SAMPLER_NEAREST_CLAMP",
                                           "SAMPLER_LINEAR_CLAMP",
                                           "SAMPLER_NEAREST_WITH_MIPMAPS_CLAMP",
                                           "SAMPLER_LINEAR_WITH_MIPMAPS_CLAMP",
                                           "SAMPLER_NEAREST_WITH_MIPMAPS_ANISOTROPIC_CLAMP",
                                           "SAMPLER_LINEAR_WITH_MIPMAPS_ANISOTROPIC_CLAMP",
                                           "SAMPLER_NEAREST_REPEAT",
                                           "SAMPLER_LINEAR_REPEAT",
                                           "SAMPLER_NEAREST_WITH_MIPMAPS_REPEAT",
                                           "SAMPLER_LINEAR_WITH_MIPMAPS_REPEAT",
                                           "SAMPLER_NEAREST_WITH_MIPMAPS_ANISOTROPIC_REPEAT",
                                           "SAMPLER_LINEAR_WITH_MIPMAPS_ANISOTROPIC_REPEAT"};
    return std::string(nameMapping[filter + (repeat == ShaderLanguage::REPEAT_ENABLE
                                                 ? ShaderLanguage::FILTER_DEFAULT
                                                 : 0)]);
}

void ShaderCompiler::DumpFunctionDeps(const SL::ShaderNode *node, const std::string &forFunc,
                                      const std::unordered_map<std::string, std::string> &funcCode,
                                      std::string &outToAdd,
                                      std::unordered_set<std::string> &added) {
    int fidx = -1;

    for (int i = 0; i < std::ssize(node->vfunctions); i++) {
        if (node->vfunctions[i].name == forFunc) {
            fidx = i;
            break;
        }
    }

    RUNIC_SHADER_FAIL_COND(fidx == -1);

    std::vector<std::string> usesFunctions;

    for (const std::string &E : node->vfunctions[fidx].usesFunction) {
        usesFunctions.push_back(E);
    }
    std::ranges::sort(usesFunctions); // ensure order is deterministic so the
                                                          // same shader is always produced

    for (int k = 0; k < std::ssize(usesFunctions); k++) {
        if (added.contains(usesFunctions[k])) {
            continue; // was added already
        }

        DumpFunctionDeps(node, usesFunctions[k], funcCode, outToAdd, added);

        SL::FunctionNode *fnode = nullptr;

        for (int i = 0; i < std::ssize(node->vfunctions); i++) {
            if (node->vfunctions[i].name == usesFunctions[k]) {
                fnode = node->vfunctions[i].function;
                break;
            }
        }

        RUNIC_SHADER_FAIL_NULL(fnode);

        outToAdd += "\n";

        std::string header;
        if (fnode->returnType == SL::TYPE_STRUCT) {
            header = Mkid(fnode->returnStructName);
        } else {
            header = Typestr(fnode->returnType);
        }

        if (fnode->returnArraySize > 0) {
            header += "[";
            header += std::to_string(fnode->returnArraySize);
            header += "]";
        }

        header += " ";
        header += Mkid(fnode->rname);
        header += "(";

        for (int i = 0; i < std::ssize(fnode->arguments); i++) {
            if (i > 0) {
                header += ", ";
            }
            header += Constr(fnode->arguments[i].isConst);
            if (fnode->arguments[i].type == SL::TYPE_STRUCT) {
                header += Qualstr(fnode->arguments[i].qualifier) +
                          Mkid(fnode->arguments[i].structName) + " " +
                          Mkid(fnode->arguments[i].name);
            } else {
                header += Qualstr(fnode->arguments[i].qualifier) +
                          Prestr(fnode->arguments[i].precision) +
                          Typestr(fnode->arguments[i].type) + " " + Mkid(fnode->arguments[i].name);
            }
            if (fnode->arguments[i].arraySize > 0) {
                header += "[";
                header += std::to_string(fnode->arguments[i].arraySize);
                header += "]";
            }
        }

        header += ")\n";
        outToAdd += header;
        outToAdd += funcCode.at(usesFunctions.at(k));

        added.insert(usesFunctions[k]);
    }
}

static std::string GetGlobalShaderUniformFromTypeAndIndex(const std::string &buffer, const std::string &index,
                                                          ShaderLanguage::DataType type, bool functionAccess) {
    const std::string open = functionAccess ? "(" : "[";
    const std::string close = functionAccess ? ")" : "]";

    const std::string v0 = buffer + open + index + close;

    switch (type) {
    case ShaderLanguage::TYPE_BOOL: {
        return "bool(floatBitsToUint(" + v0 + ".x))";
    }
    case ShaderLanguage::TYPE_BVEC2: {
        return "bvec2(floatBitsToUint(" + v0 + ".xy))";
    }
    case ShaderLanguage::TYPE_BVEC3: {
        return "bvec3(floatBitsToUint(" + v0 + ".xyz))";
    }
    case ShaderLanguage::TYPE_BVEC4: {
        return "bvec4(floatBitsToUint(" + v0 + ".xyzw))";
    }
    case ShaderLanguage::TYPE_INT: {
        return "floatBitsToInt(" + v0 + ".x)";
    }
    case ShaderLanguage::TYPE_IVEC2: {
        return "floatBitsToInt(" + v0 + ".xy)";
    }
    case ShaderLanguage::TYPE_IVEC3: {
        return "floatBitsToInt(" + v0 + ".xyz)";
    }
    case ShaderLanguage::TYPE_IVEC4: {
        return "floatBitsToInt(" + v0 + ".xyzw)";
    }
    case ShaderLanguage::TYPE_UINT: {
        return "floatBitsToUint(" + v0 + ".x)";
    }
    case ShaderLanguage::TYPE_UVEC2: {
        return "floatBitsToUint(" + v0 + ".xy)";
    }
    case ShaderLanguage::TYPE_UVEC3: {
        return "floatBitsToUint(" + v0 + ".xyz)";
    }
    case ShaderLanguage::TYPE_UVEC4: {
        return "floatBitsToUint(" + v0 + ".xyzw)";
    }
    case ShaderLanguage::TYPE_FLOAT: {
        return "(" + v0 + ".x)";
    }
    case ShaderLanguage::TYPE_VEC2: {
        return "(" + v0 + ".xy)";
    }
    case ShaderLanguage::TYPE_VEC3: {
        return "(" + v0 + ".xyz)";
    }
    case ShaderLanguage::TYPE_VEC4: {
        return "(" + v0 + ".xyzw)";
    }
    case ShaderLanguage::TYPE_MAT2: {
        const std::string v1 = buffer + open + index + "+1u" + close;
        return "mat2(" + v0 + ".xy," + v1 + ".xy)";
    }
    case ShaderLanguage::TYPE_MAT3: {
        const std::string v1 = buffer + open + index + "+1u" + close;
        const std::string v2 = buffer + open + index + "+2u" + close;

        return "mat3(" + v0 + ".xyz," + v1 + ".xyz," + v2 + ".xyz)";
    }
    case ShaderLanguage::TYPE_MAT4: {
        const std::string v1 = buffer + open + index + "+1u" + close;
        const std::string v2 = buffer + open + index + "+2u" + close;
        const std::string v3 = buffer + open + index + "+3u" + close;
        return "mat4(" + v0 + ".xyzw," + v1 + ".xyzw," + v2 + ".xyzw," + v3 + ".xyzw)";
    }
    default: {
        RUNIC_SHADER_FAIL_V("void");
    }
    }
}

std::string ShaderCompiler::DumpNodeCode(const SL::Node *inNode, int level,
                                         GeneratedCode &outGenCode, IdentifierActions &actions,
                                         const DefaultIdentifierActions &defaultActions,
                                         bool assigning, bool useScope) {
    std::string code;

    switch (inNode->type) {
    case SL::Node::NODE_TYPE_SHADER: {
        SL::ShaderNode *pnode = (SL::ShaderNode *)inNode;

        // Render modes.

        for (int i = 0; i < std::ssize(pnode->renderModes); i++) {
            if (defaultActions.renderModeDefines.contains(pnode->renderModes[i]) &&
                !m_UsedRmodeDefines.contains(pnode->renderModes[i])) {
                outGenCode.defines.push_back(
                    defaultActions.renderModeDefines.at(pnode->renderModes.at(i)));
                m_UsedRmodeDefines.insert(pnode->renderModes[i]);
            }

            if (actions.renderModeFlags.contains(pnode->renderModes[i])) {
                *actions.renderModeFlags[pnode->renderModes[i]] = true;
            }

            if (actions.renderModeValues.contains(pnode->renderModes[i])) {
                std::pair<int *, int> &p = actions.renderModeValues[pnode->renderModes[i]];
                *p.first = p.second;
            }
        }

        // Stencil modes.

        for (int i = 0; i < std::ssize(pnode->stencilModes); i++) {
            if (defaultActions.stencilModeDefines.contains(pnode->stencilModes[i]) &&
                !m_UsedSmodeDefines.contains(pnode->stencilModes[i])) {
                outGenCode.defines.push_back(defaultActions.stencilModeDefines.at(pnode->stencilModes[i]));
                m_UsedSmodeDefines.insert(pnode->stencilModes[i]);
            }

            if (actions.stencilModeValues.contains(pnode->stencilModes[i])) {
                std::pair<int *, int> &p = actions.stencilModeValues[pnode->stencilModes[i]];
                *p.first = p.second;
            }
        }

        // Stencil reference value.

        if (actions.stencilReference && pnode->stencilReference != -1) {
            *actions.stencilReference = pnode->stencilReference;
        }

        // structs

        for (int i = 0; i < std::ssize(pnode->vstructs); i++) {
            SL::StructNode *st = pnode->vstructs[i].shaderStruct;
            std::string structCode;

            structCode += "struct ";
            structCode += Mkid(pnode->vstructs[i].name);
            structCode += " ";
            structCode += "{\n";
            for (SL::MemberNode *m : st->members) {
                if (m->datatype == SL::TYPE_STRUCT) {
                    structCode += Mkid(m->structName);
                } else {
                    structCode += Prestr(m->precision);
                    structCode += Typestr(m->datatype);
                }
                structCode += " ";
                structCode += Mkid(m->name);
                if (m->arraySize > 0) {
                    structCode += "[";
                    structCode += std::to_string(m->arraySize);
                    structCode += "]";
                }
                structCode += ";\n";
            }
            structCode += "}";
            structCode += ";\n";

            for (int j = 0; j < STAGE_MAX; j++) {
                outGenCode.stageGlobals[j] += structCode;
            }
        }

        int maxTextureUniforms = 0;
        int maxUniforms = 0;

        for (const auto &E : pnode->uniforms) {
            if (SL::IsSamplerType(E.second.type)) {
                if (E.second.hint == SL::ShaderNode::Uniform::HINT_SCREEN_TEXTURE ||
                    E.second.hint == SL::ShaderNode::Uniform::HINT_NORMAL_ROUGHNESS_TEXTURE ||
                    E.second.hint == SL::ShaderNode::Uniform::HINT_DEPTH_TEXTURE ||
                    E.second.hint == SL::ShaderNode::Uniform::HINT_BLIT_SOURCE0 ||
                    E.second.hint == SL::ShaderNode::Uniform::HINT_BLIT_SOURCE1 ||
                    E.second.hint == SL::ShaderNode::Uniform::HINT_BLIT_SOURCE2 ||
                    E.second.hint == SL::ShaderNode::Uniform::HINT_BLIT_SOURCE3) {
                    continue; // Don't create uniforms in the generated code for these.
                }
                maxTextureUniforms++;
            } else {
                if (E.second.scope == SL::ShaderNode::Uniform::SCOPE_INSTANCE) {
                    continue; // Instances are indexed directly, don't need index uniforms.
                }

                maxUniforms++;
            }
        }

        outGenCode.textureUniforms.resize(maxTextureUniforms);

        std::vector<int> uniformSizes;
        std::vector<int> uniformAlignments;
        std::vector<std::string> uniformDefines;
        uniformSizes.resize(maxUniforms);
        uniformAlignments.resize(maxUniforms);
        uniformDefines.resize(maxUniforms);
        bool usesUniforms = false;

        std::vector<std::string> uniformNames;

        for (const auto &E : pnode->uniforms) {
            uniformNames.push_back(E.first);
        }

        std::ranges::sort(uniformNames); // ensure order is deterministic so the
                                                             // same shader is always produced

        for (int k = 0; k < std::ssize(uniformNames); k++) {
            const std::string &uniformName = uniformNames[k];
            const SL::ShaderNode::Uniform &uniform = pnode->uniforms[uniformName];

            std::string ucode;

            if (uniform.scope == SL::ShaderNode::Uniform::SCOPE_INSTANCE) {
                // insert, but don't generate any code.
                actions.uniforms->insert_or_assign(uniformName, uniform);
                continue; // Instances are indexed directly, don't need index uniforms.
            }

            if (uniform.hint == SL::ShaderNode::Uniform::HINT_SCREEN_TEXTURE ||
                uniform.hint == SL::ShaderNode::Uniform::HINT_NORMAL_ROUGHNESS_TEXTURE ||
                uniform.hint == SL::ShaderNode::Uniform::HINT_DEPTH_TEXTURE ||
                uniform.hint == SL::ShaderNode::Uniform::HINT_BLIT_SOURCE0 ||
                uniform.hint == SL::ShaderNode::Uniform::HINT_BLIT_SOURCE1 ||
                uniform.hint == SL::ShaderNode::Uniform::HINT_BLIT_SOURCE2 ||
                uniform.hint == SL::ShaderNode::Uniform::HINT_BLIT_SOURCE3) {
                continue; // Don't create uniforms in the generated code for these.
            }

            if (SL::IsSamplerType(uniform.type)) {
                // Texture layouts are different for OpenGL GLSL and Vulkan GLSL
                if (!kLowEndRenderer) {
                    ucode =
                        "layout(set = " + std::to_string(m_Actions.textureLayoutSet) +
                        ", binding = " +
                        std::to_string(m_Actions.baseTextureBindingIndex + uniform.textureBinding) +
                        ") ";
                }
                ucode += "uniform ";
            }

            bool isBufferGlobal = !SL::IsSamplerType(uniform.type) &&
                                  uniform.scope == SL::ShaderNode::Uniform::SCOPE_GLOBAL;

            if (isBufferGlobal) {
                // this is an integer to index the global table
                ucode += Typestr(ShaderLanguage::TYPE_UINT);
            } else {
                ucode += Prestr(uniform.precision, ShaderLanguage::IsFloatType(uniform.type));
                ucode += Typestr(uniform.type);
            }

            ucode += " " + Mkid(uniformName);
            if (uniform.arraySize > 0) {
                ucode += "[";
                ucode += std::to_string(uniform.arraySize);
                ucode += "]";
            }
            ucode += ";\n";
            if (SL::IsSamplerType(uniform.type)) {
                for (int j = 0; j < STAGE_MAX; j++) {
                    outGenCode.stageGlobals[j] += ucode;
                }

                GeneratedCode::Texture texture;
                texture.name = uniformName;
                texture.hint = uniform.hint;
                texture.type = uniform.type;
                texture.useColor = uniform.useColor;
                texture.filter = uniform.filter;
                texture.repeat = uniform.repeat;
                texture.global = uniform.scope == ShaderLanguage::ShaderNode::Uniform::SCOPE_GLOBAL;
                texture.arraySize = uniform.arraySize;
                if (texture.global) {
                    outGenCode.usesGlobalTextures = true;
                }

                outGenCode.textureUniforms[uniform.textureOrder] = texture;
            } else {
                if (!usesUniforms) {
                    usesUniforms = true;
                }
                uniformDefines[uniform.order] = ucode;
                if (isBufferGlobal) {
                    // globals are indices into the global table
                    uniformSizes[uniform.order] =
                        ShaderLanguage::GetDatatypeSize(ShaderLanguage::TYPE_UINT);
                    uniformAlignments[uniform.order] =
                        GetDatatypeAlignment(ShaderLanguage::TYPE_UINT);
                } else {
                    // The following code enforces a 16-byte alignment of uniform arrays.
                    if (uniform.arraySize > 0) {
                        int size =
                            ShaderLanguage::GetDatatypeSize(uniform.type) * uniform.arraySize;
                        int m = (16 * uniform.arraySize);
                        if ((size % m) != 0) {
                            size += m - (size % m);
                        }
                        uniformSizes[uniform.order] = size;
                        uniformAlignments[uniform.order] = 16;
                    } else {
                        uniformSizes[uniform.order] = ShaderLanguage::GetDatatypeSize(uniform.type);
                        uniformAlignments[uniform.order] = GetDatatypeAlignment(uniform.type);
                    }
                }
            }

            actions.uniforms->insert_or_assign(uniformName, uniform);
        }

        for (int i = 0; i < maxUniforms; i++) {
            outGenCode.uniforms += uniformDefines[i];
        }

        // add up
        int offset = 0;
        for (int i = 0; i < std::ssize(uniformSizes); i++) {
            int align = offset % uniformAlignments[i];

            if (align != 0) {
                offset += uniformAlignments[i] - align;
            }

            outGenCode.uniformOffsets.push_back(offset);

            offset += uniformSizes[i];
        }

        outGenCode.uniformTotalSize = offset;

        if (outGenCode.uniformTotalSize % 16 != 0) { // UBO sizes must be multiples of 16
            outGenCode.uniformTotalSize += 16 - (outGenCode.uniformTotalSize % 16);
        }

        std::uint32_t index = defaultActions.baseVaryingIndex;

        std::list<std::pair<std::string, SL::ShaderNode::Varying>> varFragToLight;

        std::vector<std::string> varyingNames;

        for (const auto &E : pnode->varyings) {
            varyingNames.push_back(E.first);
        }

        std::ranges::sort(varyingNames); // ensure order is deterministic so the
                                                             // same shader is always produced

        for (int k = 0; k < std::ssize(varyingNames); k++) {
            const std::string &varyingName = varyingNames[k];
            const SL::ShaderNode::Varying &varying = pnode->varyings[varyingName];

            if (varying.stage == SL::ShaderNode::Varying::STAGE_FRAGMENT) {
                varFragToLight.push_back(
                    std::pair<std::string, SL::ShaderNode::Varying>(varyingName, varying));
                m_FragmentVaryings.insert(varyingName);
                continue;
            }
            if (varying.type < SL::TYPE_INT) {
                continue; // Ignore boolean types to prevent crashing (if varying is just declared).
            }

            std::string vcode;
            std::string interpMode = Interpstr(varying.interpolation);
            vcode += Prestr(varying.precision, ShaderLanguage::IsFloatType(varying.type));
            vcode += Typestr(varying.type);
            vcode += " " + Mkid(varyingName);
            std::uint32_t inc = varying.GetSize();

            if (varying.arraySize > 0) {
                vcode += "[";
                vcode += std::to_string(varying.arraySize);
                vcode += "]";
            }

            vcode += ";\n";
            // GLSL ES 3.0 does not allow layout qualifiers for varyings
            if (!kLowEndRenderer) {
                outGenCode.stageGlobals[STAGE_VERTEX] +=
                    "layout(location=" + std::to_string(index) + ") ";
                outGenCode.stageGlobals[STAGE_FRAGMENT] +=
                    "layout(location=" + std::to_string(index) + ") ";
            }
            outGenCode.stageGlobals[STAGE_VERTEX] += interpMode + "out " + vcode;
            outGenCode.stageGlobals[STAGE_FRAGMENT] += interpMode + "in " + vcode;

            index += inc;
        }

        if (std::ssize(varFragToLight) > 0) {
            std::string gcode = "\n\nstruct {\n";
            for (const std::pair<std::string, SL::ShaderNode::Varying> &E : varFragToLight) {
                gcode += "\t" + Prestr(E.second.precision) + Typestr(E.second.type) + " " +
                         Mkid(E.first);
                if (E.second.arraySize > 0) {
                    gcode += "[";
                    gcode += std::to_string(E.second.arraySize);
                    gcode += "]";
                }
                gcode += ";\n";
            }
            gcode += "} frag_to_light;\n";
            outGenCode.stageGlobals[STAGE_FRAGMENT] += gcode;
        }

        for (int i = 0; i < std::ssize(pnode->vconstants); i++) {
            const SL::ShaderNode::Constant &cnode = pnode->vconstants[i];
            std::string gcode;
            gcode += Constr(true);
            gcode += Prestr(cnode.precision, ShaderLanguage::IsFloatType(cnode.type));
            if (cnode.type == SL::TYPE_STRUCT) {
                gcode += Mkid(cnode.structName);
            } else {
                gcode += Typestr(cnode.type);
            }
            gcode += " " + Mkid(std::string(cnode.name));
            if (cnode.arraySize > 0) {
                gcode += "[";
                gcode += std::to_string(cnode.arraySize);
                gcode += "]";
            }
            gcode += "=";
            gcode += DumpNodeCode(cnode.initializer, level, outGenCode, actions, defaultActions,
                                  assigning);
            gcode += ";\n";
            for (int j = 0; j < STAGE_MAX; j++) {
                outGenCode.stageGlobals[j] += gcode;
            }
        }

        std::unordered_map<std::string, std::string> functionCode;

        // code for functions
        for (int i = 0; i < std::ssize(pnode->vfunctions); i++) {
            SL::FunctionNode *fnode = pnode->vfunctions[i].function;
            m_Function = fnode;
            m_CurrentFuncName = fnode->name;
            functionCode[fnode->name] = DumpNodeCode(fnode->body, level + 1, outGenCode, actions,
                                                     defaultActions, assigning);
            m_Function = nullptr;
        }

        // place functions in actual code

        std::unordered_set<std::string> addedFuncsPerStage[STAGE_MAX];

        for (int i = 0; i < std::ssize(pnode->vfunctions); i++) {
            SL::FunctionNode *fnode = pnode->vfunctions[i].function;

            m_Function = fnode;

            m_CurrentFuncName = fnode->name;

            if (actions.entryPointStages.contains(fnode->name)) {
                Stage stage = actions.entryPointStages[fnode->name];
                DumpFunctionDeps(pnode, fnode->name, functionCode, outGenCode.stageGlobals[stage],
                                 addedFuncsPerStage[stage]);
                outGenCode.code[fnode->name] = functionCode[fnode->name];
            }

            m_Function = nullptr;
        }

        // code+=dump_node_code(pnode->body,p_level);
    } break;
    case SL::Node::NODE_TYPE_STRUCT: {
    } break;
    case SL::Node::NODE_TYPE_FUNCTION: {
    } break;
    case SL::Node::NODE_TYPE_BLOCK: {
        SL::BlockNode *bnode = (SL::BlockNode *)inNode;

        // variables
        if (!bnode->singleStatement) {
            code += Mktab(level - 1) + "{\n";
        }

        int i = 0;
        for (auto itr = bnode->statements.begin();
             itr != bnode->statements.end(); ++itr, ++i) {
            std::string scode =
                DumpNodeCode(*itr, level, outGenCode, actions, defaultActions, assigning);

            if ((*itr)->type == SL::Node::NODE_TYPE_CONTROL_FLOW || bnode->singleStatement) {
                code += scode; // use directly
                if (bnode->useCommaBetweenStatements && i + 1 < std::ssize(bnode->statements)) {
                    code += ",";
                }
            } else {
                code += Mktab(level) + scode + ";\n";
            }
        }
        if (!bnode->singleStatement) {
            code += Mktab(level - 1) + "}\n";
        }

    } break;
    case SL::Node::NODE_TYPE_VARIABLE_DECLARATION: {
        SL::VariableDeclarationNode *vdnode = (SL::VariableDeclarationNode *)inNode;

        std::string declaration;
        declaration += Constr(vdnode->isConst);
        if (vdnode->datatype == SL::TYPE_STRUCT) {
            declaration += Mkid(vdnode->structName);
        } else {
            declaration += Prestr(vdnode->precision) + Typestr(vdnode->datatype);
        }
        declaration += " ";
        for (int i = 0; i < std::ssize(vdnode->declarations); i++) {
            bool isArray = vdnode->declarations[i].size > 0;
            if (i > 0) {
                declaration += ",";
            }
            declaration += Mkid(vdnode->declarations[i].name);
            if (isArray) {
                declaration += "[";
                if (vdnode->declarations[i].sizeExpression != nullptr) {
                    declaration += DumpNodeCode(vdnode->declarations[i].sizeExpression, level,
                                                outGenCode, actions, defaultActions, assigning);
                } else {
                    declaration += std::to_string(vdnode->declarations[i].size);
                }
                declaration += "]";
            }

            if (!isArray || vdnode->declarations[i].singleExpression) {
                if (!vdnode->declarations[i].initializer.empty()) {
                    declaration += "=";
                    declaration += DumpNodeCode(vdnode->declarations[i].initializer[0], level,
                                                outGenCode, actions, defaultActions, assigning);
                }
            } else {
                int size = std::ssize(vdnode->declarations[i].initializer);
                if (size > 0) {
                    declaration += "=";
                    if (vdnode->datatype == SL::TYPE_STRUCT) {
                        declaration += Mkid(vdnode->structName);
                    } else {
                        declaration += Typestr(vdnode->datatype);
                    }
                    declaration += "[";
                    declaration += std::to_string(size);
                    declaration += "]";
                    declaration += "(";
                    for (int j = 0; j < size; j++) {
                        if (j > 0) {
                            declaration += ",";
                        }
                        declaration += DumpNodeCode(vdnode->declarations[i].initializer[j], level,
                                                    outGenCode, actions, defaultActions, assigning);
                    }
                    declaration += ")";
                }
            }
        }

        code += declaration;
    } break;
    case SL::Node::NODE_TYPE_VARIABLE: {
        SL::VariableNode *vnode = (SL::VariableNode *)inNode;
        bool useFragmentVarying = false;

        if (!vnode->isLocal && !(actions.entryPointStages.contains(m_CurrentFuncName) &&
                                 actions.entryPointStages[m_CurrentFuncName] == STAGE_VERTEX)) {
            if (assigning) {
                if (m_Shader->varyings.contains(vnode->name)) {
                    useFragmentVarying = true;
                }
            } else {
                if (m_FragmentVaryings.contains(vnode->name)) {
                    useFragmentVarying = true;
                }
            }
        }

        if (assigning && actions.writeFlagPointers.contains(vnode->name)) {
            *actions.writeFlagPointers[vnode->name] = true;
        }

        if (defaultActions.usageDefines.contains(vnode->name) &&
            !m_UsedNameDefines.contains(vnode->name)) {
            std::string define = defaultActions.usageDefines.at(vnode->name);
            if (define.starts_with("@")) {
                define = defaultActions.usageDefines.at(define.substr(1));
            }
            outGenCode.defines.push_back(define);
            m_UsedNameDefines.insert(vnode->name);
        }

        if (actions.usageFlagPointers.contains(vnode->name) &&
            !m_UsedFlagPointers.contains(vnode->name)) {
            *actions.usageFlagPointers[vnode->name] = true;
            m_UsedFlagPointers.insert(vnode->name);
        }

        if (defaultActions.renames.contains(vnode->name)) {
            code = defaultActions.renames.at(vnode->name);
        } else {
            bool paramFound = false;
            if (m_Function) {
                for (const SL::FunctionNode::Argument &argument : m_Function->arguments) {
                    if (argument.name == vnode->name) {
                        paramFound = true;
                        break;
                    }
                }
            }
            if (!paramFound && m_Shader->uniforms.contains(vnode->name)) {
                // its a uniform!
                const ShaderLanguage::ShaderNode::Uniform &u = m_Shader->uniforms.at(vnode->name);
                if (u.IsTexture()) {
                    std::string name;
                    if (u.hint == ShaderLanguage::ShaderNode::Uniform::HINT_SCREEN_TEXTURE) {
                        name = "color_buffer";
                        if (u.filter >= ShaderLanguage::FILTER_NEAREST_MIPMAP) {
                            outGenCode.usesScreenTextureMipmaps = true;
                        }
                        outGenCode.usesScreenTexture = true;
                    } else if (u.hint ==
                               ShaderLanguage::ShaderNode::Uniform::HINT_NORMAL_ROUGHNESS_TEXTURE) {
                        name = "normal_roughness_buffer";
                        outGenCode.usesNormalRoughnessTexture = true;
                    } else if (u.hint == ShaderLanguage::ShaderNode::Uniform::HINT_DEPTH_TEXTURE) {
                        name = "depth_buffer";
                        outGenCode.usesDepthTexture = true;
                    } else if (u.hint == ShaderLanguage::ShaderNode::Uniform::HINT_BLIT_SOURCE0) {
                        name = "source0";
                    } else if (u.hint == ShaderLanguage::ShaderNode::Uniform::HINT_BLIT_SOURCE1) {
                        name = "source1";
                    } else if (u.hint == ShaderLanguage::ShaderNode::Uniform::HINT_BLIT_SOURCE2) {
                        name = "source2";
                    } else if (u.hint == ShaderLanguage::ShaderNode::Uniform::HINT_BLIT_SOURCE3) {
                        name = "source3";
                    } else {
                        name = Mkid(vnode->name); // texture, use as is
                    }

                    code = name;
                } else {
                    // a scalar or vector
                    if (u.scope == ShaderLanguage::ShaderNode::Uniform::SCOPE_GLOBAL) {
                        code = m_Actions.baseUniformString + Mkid(vnode->name); // texture, use as
                                                                                // is
                        // global variable, this means the code points to an index to the global
                        // table
                        code =
                            GetGlobalShaderUniformFromTypeAndIndex(defaultActions.globalBufferArrayVariable, code,
                                                                   u.type, defaultActions.globalBufferArrayIsTexture);
                    } else if (u.scope == ShaderLanguage::ShaderNode::Uniform::SCOPE_INSTANCE) {
                        // instance variable, index it as such
                        code = "(" + defaultActions.instanceUniformIndexVariable + "+" +
                               std::to_string(u.instanceIndex) + "u)";
                        code =
                            GetGlobalShaderUniformFromTypeAndIndex(defaultActions.globalBufferArrayVariable, code,
                                                                   u.type, defaultActions.globalBufferArrayIsTexture);
                    } else {
                        // regular uniform, index from UBO
                        code = m_Actions.baseUniformString + Mkid(vnode->name);
                    }
                }

            } else {
                if (useFragmentVarying) {
                    code = "frag_to_light.";
                }
                code += Mkid(vnode->name); // its something else (local var most likely) use as is
            }
        }

        if (vnode->name == m_TimeName) {
            if (actions.entryPointStages.contains(m_CurrentFuncName) &&
                actions.entryPointStages[m_CurrentFuncName] == STAGE_VERTEX) {
                outGenCode.usesVertexTime = true;
            }
            if (actions.entryPointStages.contains(m_CurrentFuncName) &&
                actions.entryPointStages[m_CurrentFuncName] == STAGE_FRAGMENT) {
                outGenCode.usesFragmentTime = true;
            }
        }

    } break;
    case SL::Node::NODE_TYPE_ARRAY_CONSTRUCT: {
        SL::ArrayConstructNode *acnode = (SL::ArrayConstructNode *)inNode;
        int sz = std::ssize(acnode->initializer);
        if (acnode->datatype == SL::TYPE_STRUCT) {
            code += Mkid(acnode->structName);
        } else {
            code += Typestr(acnode->datatype);
        }
        code += "[";
        code += std::to_string(std::ssize(acnode->initializer));
        code += "]";
        code += "(";
        for (int i = 0; i < sz; i++) {
            code += DumpNodeCode(acnode->initializer[i], level, outGenCode, actions, defaultActions,
                                 assigning);
            if (i != sz - 1) {
                code += ", ";
            }
        }
        code += ")";
    } break;
    case SL::Node::NODE_TYPE_ARRAY: {
        SL::ArrayNode *anode = (SL::ArrayNode *)inNode;
        bool useFragmentVarying = false;

        if (!anode->isLocal && !(actions.entryPointStages.contains(m_CurrentFuncName) &&
                                 actions.entryPointStages[m_CurrentFuncName] == STAGE_VERTEX)) {
            if (anode->assignExpression != nullptr && m_Shader->varyings.contains(anode->name)) {
                useFragmentVarying = true;
            } else {
                if (assigning) {
                    if (m_Shader->varyings.contains(anode->name)) {
                        useFragmentVarying = true;
                    }
                } else {
                    if (m_FragmentVaryings.contains(anode->name)) {
                        useFragmentVarying = true;
                    }
                }
            }
        }

        if (assigning && actions.writeFlagPointers.contains(anode->name)) {
            *actions.writeFlagPointers[anode->name] = true;
        }

        if (defaultActions.usageDefines.contains(anode->name) &&
            !m_UsedNameDefines.contains(anode->name)) {
            std::string define = defaultActions.usageDefines.at(anode->name);
            if (define.starts_with("@")) {
                define = defaultActions.usageDefines.at(define.substr(1));
            }
            outGenCode.defines.push_back(define);
            m_UsedNameDefines.insert(anode->name);
        }

        if (actions.usageFlagPointers.contains(anode->name) &&
            !m_UsedFlagPointers.contains(anode->name)) {
            *actions.usageFlagPointers[anode->name] = true;
            m_UsedFlagPointers.insert(anode->name);
        }

        if (defaultActions.renames.contains(anode->name)) {
            code = defaultActions.renames.at(anode->name);
        } else {
            bool paramFound = false;
            if (m_Function) {
                for (const SL::FunctionNode::Argument &argument : m_Function->arguments) {
                    if (argument.name == anode->name) {
                        paramFound = true;
                        break;
                    }
                }
            }
            if (!paramFound && m_Shader->uniforms.contains(anode->name)) {
                // its a uniform!
                const ShaderLanguage::ShaderNode::Uniform &u = m_Shader->uniforms.at(anode->name);
                if (u.IsTexture()) {
                    code = Mkid(anode->name); // texture, use as is
                } else {
                    // a scalar or vector
                    if (u.scope == ShaderLanguage::ShaderNode::Uniform::SCOPE_GLOBAL) {
                        code = m_Actions.baseUniformString + Mkid(anode->name); // texture, use as
                                                                                // is
                        // global variable, this means the code points to an index to the global
                        // table
                        code =
                            GetGlobalShaderUniformFromTypeAndIndex(defaultActions.globalBufferArrayVariable, code,
                                                                   u.type, defaultActions.globalBufferArrayIsTexture);
                    } else if (u.scope == ShaderLanguage::ShaderNode::Uniform::SCOPE_INSTANCE) {
                        // instance variable, index it as such
                        code = "(" + defaultActions.instanceUniformIndexVariable + "+" +
                               std::to_string(u.instanceIndex) + "u)";
                        code =
                            GetGlobalShaderUniformFromTypeAndIndex(defaultActions.globalBufferArrayVariable, code,
                                                                   u.type, defaultActions.globalBufferArrayIsTexture);
                    } else {
                        // regular uniform, index from UBO
                        code = m_Actions.baseUniformString + Mkid(anode->name);
                    }
                }
            } else {
                if (useFragmentVarying) {
                    code = "frag_to_light.";
                }
                code += Mkid(anode->name);
            }
        }

        if (anode->callExpression != nullptr) {
            code += ".";
            code += DumpNodeCode(anode->callExpression, level, outGenCode, actions, defaultActions,
                                 assigning, false);
        } else if (anode->indexExpression != nullptr) {
            code += "[";
            code += DumpNodeCode(anode->indexExpression, level, outGenCode, actions, defaultActions,
                                 assigning);
            code += "]";
        } else if (anode->assignExpression != nullptr) {
            code += "=";
            code += DumpNodeCode(anode->assignExpression, level, outGenCode, actions,
                                 defaultActions, true, false);
        }

        if (anode->name == m_TimeName) {
            if (actions.entryPointStages.contains(m_CurrentFuncName) &&
                actions.entryPointStages[m_CurrentFuncName] == STAGE_VERTEX) {
                outGenCode.usesVertexTime = true;
            }
            if (actions.entryPointStages.contains(m_CurrentFuncName) &&
                actions.entryPointStages[m_CurrentFuncName] == STAGE_FRAGMENT) {
                outGenCode.usesFragmentTime = true;
            }
        }

    } break;
    case SL::Node::NODE_TYPE_CONSTANT: {
        SL::ConstantNode *cnode = (SL::ConstantNode *)inNode;

        if (cnode->arraySize == 0) {
            return GetConstantText(cnode->datatype, cnode->values);
        } else {
            if (cnode->GetDatatype() == SL::TYPE_STRUCT) {
                code += Mkid(cnode->structName);
            } else {
                code += Typestr(cnode->datatype);
            }
            code += "[";
            code += std::to_string(cnode->arraySize);
            code += "]";
            code += "(";
            for (int i = 0; i < cnode->arraySize; i++) {
                if (i > 0) {
                    code += ",";
                } else {
                    code += "";
                }
                code += DumpNodeCode(cnode->arrayDeclarations[0].initializer[i], level, outGenCode,
                                     actions, defaultActions, assigning);
            }
            code += ")";
        }

    } break;
    case SL::Node::NODE_TYPE_OPERATOR: {
        SL::OperatorNode *onode = (SL::OperatorNode *)inNode;

        switch (onode->op) {
        case SL::OP_ASSIGN:
        case SL::OP_ASSIGN_ADD:
        case SL::OP_ASSIGN_SUB:
        case SL::OP_ASSIGN_MUL:
        case SL::OP_ASSIGN_DIV:
        case SL::OP_ASSIGN_SHIFT_LEFT:
        case SL::OP_ASSIGN_SHIFT_RIGHT:
        case SL::OP_ASSIGN_MOD:
        case SL::OP_ASSIGN_BIT_AND:
        case SL::OP_ASSIGN_BIT_OR:
        case SL::OP_ASSIGN_BIT_XOR:
            code = DumpNodeCode(onode->arguments[0], level, outGenCode, actions, defaultActions,
                                true) +
                   Opstr(onode->op) +
                   DumpNodeCode(onode->arguments[1], level, outGenCode, actions, defaultActions,
                                assigning);
            break;
        case SL::OP_BIT_INVERT:
        case SL::OP_NEGATE:
        case SL::OP_NOT:
        case SL::OP_DECREMENT:
        case SL::OP_INCREMENT: {
            const std::string nodeCode = DumpNodeCode(onode->arguments[0], level, outGenCode,
                                                      actions, defaultActions, assigning);

            if (onode->op == SL::OP_NEGATE &&
                nodeCode.starts_with("-")) { // To prevent writing unary minus twice.
                code = nodeCode;
            } else {
                code = Opstr(onode->op) + nodeCode;
            }

        } break;
        case SL::OP_POST_DECREMENT:
        case SL::OP_POST_INCREMENT:
            code = DumpNodeCode(onode->arguments[0], level, outGenCode, actions, defaultActions,
                                assigning) +
                   Opstr(onode->op);
            break;
        case SL::OP_CALL:
        case SL::OP_STRUCT:
        case SL::OP_CONSTRUCT: {
            RUNIC_SHADER_FAIL_COND_V(onode->arguments[0]->type != SL::Node::NODE_TYPE_VARIABLE,
                                     std::string());
            const SL::VariableNode *vnode =
                static_cast<const SL::VariableNode *>(onode->arguments[0]);
            const SL::FunctionNode *func = nullptr;
            const bool isInternalFunc = m_InternalFunctions.contains(vnode->name);

            if (!isInternalFunc) {
                for (int i = 0; i < std::ssize(m_Shader->vfunctions); i++) {
                    if (m_Shader->vfunctions[i].name == vnode->name) {
                        func = m_Shader->vfunctions[i].function;
                        break;
                    }
                }
            }

            bool isTextureFunc = false;
            bool isScreenTexture = false;
            bool isRadianceTexture = false;
            bool textureFuncNoUv = false;
            bool textureFuncReturnsData = false;
            bool textureFuncSimple = false;

            if (onode->op == SL::OP_STRUCT) {
                code += Mkid(vnode->name);
            } else if (onode->op == SL::OP_CONSTRUCT) {
                code += std::string(vnode->name);
            } else {
                if (actions.usageFlagPointers.contains(vnode->name) &&
                    !m_UsedFlagPointers.contains(vnode->name)) {
                    *actions.usageFlagPointers[vnode->name] = true;
                    m_UsedFlagPointers.insert(vnode->name);
                }

                if (isInternalFunc) {
                    code += vnode->name;
                    isTextureFunc = m_TextureFunctions.contains(vnode->name);
                    textureFuncNoUv =
                        (vnode->name == "textureSize" || vnode->name == "textureQueryLevels");
                    textureFuncReturnsData = textureFuncNoUv || vnode->name == "textureQueryLod";
                    textureFuncSimple = vnode->name == "texture";
                } else if (defaultActions.renames.contains(vnode->name)) {
                    code += defaultActions.renames.at(vnode->name);
                } else {
                    code += Mkid(vnode->rname);
                }
            }

            code += "(";

            // if color backbuffer, depth backbuffer or normal roughness texture is used,
            // we will add logic to automatically switch between
            // sampler2D and sampler2D array and vec2 UV and vec3 UV.
            bool multiviewUvNeeded = false;
            bool isNormalRoughnessTexture = false;

            for (int i = 1; i < std::ssize(onode->arguments); i++) {
                if (i > 1) {
                    code += ", ";
                }

                bool isOutQualifier = false;
                if (isInternalFunc) {
                    isOutQualifier = SL::IsBuiltinFuncOutParameter(vnode->name, i - 1);
                } else if (func != nullptr) {
                    const SL::ArgumentQualifier qualifier = func->arguments[i - 1].qualifier;
                    isOutQualifier = qualifier == SL::ARGUMENT_QUALIFIER_OUT ||
                                     qualifier == SL::ARGUMENT_QUALIFIER_INOUT;
                }

                if (isOutQualifier) {
                    std::string name;
                    bool found = false;
                    {
                        const SL::Node *node = onode->arguments[i];

                        bool done = false;
                        do {
                            switch (node->type) {
                            case SL::Node::NODE_TYPE_VARIABLE: {
                                name = static_cast<const SL::VariableNode *>(node)->name;
                                done = true;
                                found = true;
                            } break;
                            case SL::Node::NODE_TYPE_MEMBER: {
                                node = static_cast<const SL::MemberNode *>(node)->owner;
                            } break;
                            default: {
                                done = true;
                            } break;
                            }
                        } while (!done);
                    }

                    if (found && actions.writeFlagPointers.contains(name)) {
                        *actions.writeFlagPointers[name] = true;
                    }
                }

                std::string nodeCode = DumpNodeCode(onode->arguments[i], level, outGenCode, actions,
                                                    defaultActions, assigning);
                if (isTextureFunc && i == 1) {
                    // If we're doing a texture lookup we need to check our texture argument
                    std::string textureUniform;
                    bool correctTextureUniform = false;

                    switch (onode->arguments[i]->type) {
                    case SL::Node::NODE_TYPE_VARIABLE: {
                        const SL::VariableNode *varnode =
                            static_cast<const SL::VariableNode *>(onode->arguments[i]);
                        textureUniform = varnode->name;
                        correctTextureUniform = true;
                    } break;
                    case SL::Node::NODE_TYPE_ARRAY: {
                        const SL::ArrayNode *anode =
                            static_cast<const SL::ArrayNode *>(onode->arguments[i]);
                        textureUniform = anode->name;
                        correctTextureUniform = true;
                    } break;
                    default:
                        break;
                    }

                    if (correctTextureUniform && !kLowEndRenderer) {
                        // Need to map from texture to sampler in order to sample when using Vulkan
                        // GLSL.
                        std::string samplerName;
                        bool isDepthTexture = false;

                        if (m_Actions.customSamplers.contains(textureUniform)) {
                            samplerName = m_Actions.customSamplers[textureUniform];
                        } else {
                            if (m_Shader->uniforms.contains(textureUniform)) {
                                const ShaderLanguage::ShaderNode::Uniform &u =
                                    m_Shader->uniforms.at(textureUniform);
                                if (u.hint ==
                                    ShaderLanguage::ShaderNode::Uniform::HINT_SCREEN_TEXTURE) {
                                    isScreenTexture = true;
                                } else if (u.hint == ShaderLanguage::ShaderNode::Uniform::
                                                         HINT_DEPTH_TEXTURE) {
                                    isDepthTexture = true;
                                } else if (u.hint == ShaderLanguage::ShaderNode::Uniform::
                                                         HINT_NORMAL_ROUGHNESS_TEXTURE) {
                                    isNormalRoughnessTexture = true;
                                }
                                samplerName = GetSamplerName(u.filter, u.repeat);
                            } else {
                                bool found = false;

                                for (int j = 0; j < std::ssize(m_Function->arguments); j++) {
                                    if (m_Function->arguments[j].name == textureUniform) {
                                        if (m_Function->arguments[j].texBuiltinCheck) {
                                            RUNIC_SHADER_CONTINUE(
                                                !m_Actions.customSamplers.contains(
                                                    m_Function->arguments[j].texBuiltin));
                                            samplerName =
                                                m_Actions.customSamplers[m_Function->arguments[j]
                                                                             .texBuiltin];
                                            found = true;
                                            break;
                                        }
                                        if (m_Function->arguments[j].texArgumentCheck) {
                                            if (m_Function->arguments[j].texHint ==
                                                ShaderLanguage::ShaderNode::Uniform::
                                                    HINT_SCREEN_TEXTURE) {
                                                isScreenTexture = true;
                                            } else if (m_Function->arguments[j].texHint ==
                                                       ShaderLanguage::ShaderNode::Uniform::
                                                           HINT_DEPTH_TEXTURE) {
                                                isDepthTexture = true;
                                            } else if (m_Function->arguments[j].texHint ==
                                                       ShaderLanguage::ShaderNode::Uniform::
                                                           HINT_NORMAL_ROUGHNESS_TEXTURE) {
                                                isNormalRoughnessTexture = true;
                                            }
                                            samplerName = GetSamplerName(
                                                m_Function->arguments[j].texArgumentFilter,
                                                m_Function->arguments[j].texArgumentRepeat);
                                            found = true;
                                            break;
                                        }
                                    }
                                }
                                if (!found) {
                                    // function was most likely unused, so use anything (compiler
                                    // will remove it anyway)
                                    samplerName = GetSamplerName(ShaderLanguage::FILTER_DEFAULT,
                                                                 ShaderLanguage::REPEAT_DEFAULT);
                                }
                            }
                        }

                        if (textureUniform == "RADIANCE") {
                            isRadianceTexture = true;
                        }

                        std::string dataTypeName = "";
                        if (m_Actions.checkMultiviewSamplers &&
                            (isScreenTexture || isDepthTexture || isNormalRoughnessTexture)) {
                            dataTypeName = "multiviewSampler";
                            multiviewUvNeeded = true;
                        } else if (isRadianceTexture) {
                            // We need to use an explicit level of detail to avoid mip mapping
                            // artifacts caused by the octahedral discontinuity.
                            if (textureFuncSimple) {
                                code = ReplaceAll(code, "texture(", "textureLod(");
                            }
                            dataTypeName = "sampler2D";
                        } else {
                            dataTypeName =
                                ShaderLanguage::GetDatatypeName(onode->arguments[i]->GetDatatype());
                        }

                        code += dataTypeName + "(" + nodeCode + ", " + samplerName + ")";
                    } else if (correctTextureUniform && kLowEndRenderer) {
                        // Texture function on low end hardware (i.e. OpenGL).

                        if (m_Shader->uniforms.contains(textureUniform)) {
                            const ShaderLanguage::ShaderNode::Uniform &u =
                                m_Shader->uniforms.at(textureUniform);
                            if (m_Actions.checkMultiviewSamplers) {
                                if (u.hint ==
                                    ShaderLanguage::ShaderNode::Uniform::HINT_SCREEN_TEXTURE) {
                                    multiviewUvNeeded = true;
                                } else if (u.hint == ShaderLanguage::ShaderNode::Uniform::
                                                         HINT_DEPTH_TEXTURE) {
                                    multiviewUvNeeded = true;
                                } else if (u.hint == ShaderLanguage::ShaderNode::Uniform::
                                                         HINT_NORMAL_ROUGHNESS_TEXTURE) {
                                    multiviewUvNeeded = true;
                                }
                            }
                            if (u.hint ==
                                ShaderLanguage::ShaderNode::Uniform::HINT_SCREEN_TEXTURE) {
                                isScreenTexture = true;
                            }
                        }

                        code += nodeCode;
                    } else {
                        code += nodeCode;
                    }
                } else if (multiviewUvNeeded && !textureFuncNoUv && i == 2) {
                    // UV coordinate after using color, depth or normal roughness texture.
                    nodeCode = "multiview_uv(" + nodeCode + ".xy)";

                    code += nodeCode;
                } else if (isRadianceTexture && !textureFuncNoUv && i == 2) {
                    nodeCode = "vec3_to_oct_with_border(" + nodeCode + ", params.border_size)";

                    // Need an explicit level of detail if one isn't provided by the user.
                    if (textureFuncSimple && std::ssize(onode->arguments) == 3) {
                        nodeCode += ", 0.0";
                    }

                    code += nodeCode;
                } else {
                    code += nodeCode;
                }
            }
            code += ")";
            if (isScreenTexture && !textureFuncReturnsData && m_Actions.applyLuminanceMultiplier) {
                if (kLowEndRenderer) {
                    code = "(" + code +
                           " / vec4(vec3(scene_data_block.data.luminance_multiplier), 1.0))";
                } else {
                    code = "(" + code + " * vec4(vec3(sc_luminance_multiplier()), 1.0))";
                }
            }
            if (isNormalRoughnessTexture && !textureFuncReturnsData) {
                code = "normal_roughness_compatibility(" + code + ")";
            }
        } break;
        case SL::OP_INDEX: {
            code += DumpNodeCode(onode->arguments[0], level, outGenCode, actions, defaultActions,
                                 assigning);
            code += "[";
            code += DumpNodeCode(onode->arguments[1], level, outGenCode, actions, defaultActions,
                                 assigning);
            code += "]";

        } break;
        case SL::OP_SELECT_IF: {
            code += "(";
            code += DumpNodeCode(onode->arguments[0], level, outGenCode, actions, defaultActions,
                                 assigning);
            code += "?";
            code += DumpNodeCode(onode->arguments[1], level, outGenCode, actions, defaultActions,
                                 assigning);
            code += ":";
            code += DumpNodeCode(onode->arguments[2], level, outGenCode, actions, defaultActions,
                                 assigning);
            code += ")";

        } break;
        case SL::OP_EMPTY: {
            // Semicolon (or empty statement) - ignored.
        } break;

        default: {
            if (useScope) {
                code += "(";
            }
            code += DumpNodeCode(onode->arguments[0], level, outGenCode, actions, defaultActions,
                                 assigning) +
                    " " + Opstr(onode->op) + " " +
                    DumpNodeCode(onode->arguments[1], level, outGenCode, actions, defaultActions,
                                 assigning);
            if (useScope) {
                code += ")";
            }
            break;
        }
        }

    } break;
    case SL::Node::NODE_TYPE_CONTROL_FLOW: {
        SL::ControlFlowNode *cfnode = (SL::ControlFlowNode *)inNode;
        if (cfnode->flowOp == SL::FLOW_OP_IF) {
            code += Mktab(level) + "if (" +
                    DumpNodeCode(cfnode->expressions[0], level, outGenCode, actions, defaultActions,
                                 assigning) +
                    ")\n";
            code += DumpNodeCode(cfnode->blocks[0], level + 1, outGenCode, actions, defaultActions,
                                 assigning);
            if (std::ssize(cfnode->blocks) == 2) {
                code += Mktab(level) + "else\n";
                code += DumpNodeCode(cfnode->blocks[1], level + 1, outGenCode, actions,
                                     defaultActions, assigning);
            }
        } else if (cfnode->flowOp == SL::FLOW_OP_SWITCH) {
            code += Mktab(level) + "switch (" +
                    DumpNodeCode(cfnode->expressions[0], level, outGenCode, actions, defaultActions,
                                 assigning) +
                    ")\n";
            code += DumpNodeCode(cfnode->blocks[0], level + 1, outGenCode, actions, defaultActions,
                                 assigning);
        } else if (cfnode->flowOp == SL::FLOW_OP_CASE) {
            code += Mktab(level) + "case " +
                    DumpNodeCode(cfnode->expressions[0], level, outGenCode, actions, defaultActions,
                                 assigning) +
                    ":\n";
            code += DumpNodeCode(cfnode->blocks[0], level + 1, outGenCode, actions, defaultActions,
                                 assigning);
        } else if (cfnode->flowOp == SL::FLOW_OP_DEFAULT) {
            code += Mktab(level) + "default:\n";
            code += DumpNodeCode(cfnode->blocks[0], level + 1, outGenCode, actions, defaultActions,
                                 assigning);
        } else if (cfnode->flowOp == SL::FLOW_OP_DO) {
            code += Mktab(level) + "do";
            code += DumpNodeCode(cfnode->blocks[0], level + 1, outGenCode, actions, defaultActions,
                                 assigning);
            code += Mktab(level) + "while (" +
                    DumpNodeCode(cfnode->expressions[0], level, outGenCode, actions, defaultActions,
                                 assigning) +
                    ");";
        } else if (cfnode->flowOp == SL::FLOW_OP_WHILE) {
            code += Mktab(level) + "while (" +
                    DumpNodeCode(cfnode->expressions[0], level, outGenCode, actions, defaultActions,
                                 assigning) +
                    ")\n";
            code += DumpNodeCode(cfnode->blocks[0], level + 1, outGenCode, actions, defaultActions,
                                 assigning);
        } else if (cfnode->flowOp == SL::FLOW_OP_FOR) {
            std::string left = DumpNodeCode(cfnode->blocks[0], level, outGenCode, actions,
                                            defaultActions, assigning);
            std::string middle = DumpNodeCode(cfnode->blocks[1], level, outGenCode, actions,
                                              defaultActions, assigning);
            std::string right = DumpNodeCode(cfnode->blocks[2], level, outGenCode, actions,
                                             defaultActions, assigning);
            code += Mktab(level) + "for (" + left + ";" + middle + ";" + right + ")\n";
            code += DumpNodeCode(cfnode->blocks[3], level + 1, outGenCode, actions, defaultActions,
                                 assigning);

        } else if (cfnode->flowOp == SL::FLOW_OP_RETURN) {
            if (std::ssize(cfnode->expressions)) {
                code = "return " +
                       DumpNodeCode(cfnode->expressions[0], level, outGenCode, actions,
                                    defaultActions, assigning) +
                       ";";
            } else {
                code = "return;";
            }
        } else if (cfnode->flowOp == SL::FLOW_OP_DISCARD) {
            if (defaultActions.usageDefines.contains("DISCARD") && !m_UsedNameDefines.contains("DISCARD")) {
                std::string define = defaultActions.usageDefines.at("DISCARD");
                if (define.starts_with("@")) {
                    define = defaultActions.usageDefines.at(define.substr(1));
                }
                outGenCode.defines.push_back(define);
                m_UsedNameDefines.insert("DISCARD");
            }

            if (actions.usageFlagPointers.contains("DISCARD") &&
                !m_UsedFlagPointers.contains("DISCARD")) {
                *actions.usageFlagPointers["DISCARD"] = true;
                m_UsedFlagPointers.insert("DISCARD");
            }

            code = "discard;";
        } else if (cfnode->flowOp == SL::FLOW_OP_CONTINUE) {
            code = "continue;";
        } else if (cfnode->flowOp == SL::FLOW_OP_BREAK) {
            code = "break;";
        }

    } break;
    case SL::Node::NODE_TYPE_MEMBER: {
        SL::MemberNode *mnode = (SL::MemberNode *)inNode;
        std::string name;
        if (mnode->basetype == SL::TYPE_STRUCT) {
            name = Mkid(mnode->name);
        } else {
            name = mnode->name;
        }
        code = DumpNodeCode(mnode->owner, level, outGenCode, actions, defaultActions, assigning) +
               "." + name;
        if (mnode->indexExpression != nullptr) {
            code += "[";
            code += DumpNodeCode(mnode->indexExpression, level, outGenCode, actions, defaultActions,
                                 assigning);
            code += "]";
        } else if (mnode->assignExpression != nullptr) {
            code += "=";
            code += DumpNodeCode(mnode->assignExpression, level, outGenCode, actions,
                                 defaultActions, true, false);
        } else if (mnode->callExpression != nullptr) {
            code += ".";
            code += DumpNodeCode(mnode->callExpression, level, outGenCode, actions, defaultActions,
                                 assigning, false);
        }
    } break;
    }

    return code;
}

ShaderLanguage::DataType ShaderCompiler::GetGlobalShaderUniformType(const std::string &name) {
    const RSE::GlobalShaderParameterType gvt = m_MaterialStorage->GlobalShaderParameterGetType(name);
    return MaterialStorage::GlobalShaderUniformTypeGetShaderDatatype(gvt);
}

ShaderStatus ShaderCompiler::Compile(ShaderMode mode, const std::string &code,
                                     IdentifierActions *actions, const std::string &path,
                                     GeneratedCode &outGenCode) {
    SL::ShaderCompileInfo info;
    info.functions = ShaderTypes::Get().GetFunctions(mode);
    info.renderModes = ShaderTypes::Get().GetModes(mode);
    info.stencilModes = ShaderTypes::Get().GetStencilModes(mode);
    info.shaderTypes = ShaderTypes::Get().GetTypes();
    // Godot's parser checks a global uniform against the material storage in the editor only
    // (Engine::is_editor_hint()): the function is given when the material storage is the editor's (D110).
    if (m_MaterialStorage != nullptr && m_MaterialStorage->GetEditorHint()) {
        info.globalShaderUniformTypeFunc = [this](const std::string &name) { return GetGlobalShaderUniformType(name); };
    } else {
        info.globalShaderUniformTypeFunc = nullptr;
    }
    info.baseVaryingIndex = m_Actions.baseVaryingIndex;

    ShaderStatus err = m_Parser.Compile(code, info);

    if (err != ShaderStatus::Ok) {
        const std::vector<ShaderLanguage::FilePosition> includePositions =
            m_Parser.GetIncludePositions();

        // Godot's HashMap keeps the files in the order they first appear (its [] adds a file the first time).
        std::string current;
        std::vector<std::pair<std::string, std::vector<std::string>>> includes;
        const auto fileLines = [&includes](const std::string &file) -> std::vector<std::string> & {
            for (auto &[includePath, lines] : includes) {
                if (includePath == file) {
                    return lines;
                }
            }
            return includes.emplace_back(file, std::vector<std::string>()).second;
        };
        fileLines("") = std::vector<std::string>();
        std::vector<std::string> includeStack;
        const std::vector<std::string> shaderLines = Split(code, "\n");

        // Reconstruct the files.
        for (int i = 0; i < int(shaderLines.size()); i++) {
            std::string l = shaderLines[i];
            if (l.starts_with(kIncludeEnterHint)) {
                const std::string incPath = ReplaceFirst(l, kIncludeEnterHint, "");

                l = "#include \"" + incPath + "\"";
                fileLines(current).push_back("#include \"" + incPath + "\""); // Restore the include directive
                includeStack.push_back(current);
                current = incPath;
                fileLines(incPath) = std::vector<std::string>();

            } else if (l.starts_with(kIncludeExitHint)) {
                if (includeStack.size()) {
                    current = includeStack[includeStack.size() - 1];
                    includeStack.resize(includeStack.size() - 1);
                }
            } else {
                fileLines(current).push_back(l);
            }
        }

        // Print the files.
        for (const auto &[includePath, lines] : includes) {
            int errLine = kNoErrorLine;
            for (const ShaderLanguage::FilePosition &includePosition : includePositions) {
                if (includePosition.file == includePath) {
                    errLine = includePosition.line;
                }
            }
            if (errLine < 0) {
                // Skip files that don't contain errors.
                continue;
            }

            if (includePath.empty()) {
                if (path == "") {
                    RUNIC_LOG_INFO("RUNIC: shader compiler: --Main Shader--");
                } else {
                    RUNIC_LOG_INFO("RUNIC: shader compiler: --{}--", path);
                }
            } else {
                RUNIC_LOG_INFO("RUNIC: shader compiler: --{}--", includePath);
            }
            const std::vector<std::string> &v = lines;
            for (int i = 0; i < int(v.size()); i++) {
                if (i == errLine - 1) {
                    // Mark the error line to be visible without having to look at
                    // the trace at the end.
                    RUNIC_LOG_INFO("RUNIC: shader compiler: E{:4}-> {}", i + 1, v[i]);
                } else if (i >= errLine - 1 - kLinesAroundError && i <= errLine - 1 + kLinesAroundError) {
                    // Print 4 lines around the error line.
                    RUNIC_LOG_INFO("RUNIC: shader compiler: {:5} | {}", i + 1, v[i]);
                }
            }
        }

        // Where the error is: the innermost included file when the parser was inside one, else the shader itself.
        // Godot prints it as a shader error; the caller also gets it (the diagnostic).
        m_Diagnostic = ShaderDiagnostic{};
        if (std::ssize(includePositions) > kOutsideIncludes) {
            m_Diagnostic.file = includePositions.back().file;
            m_Diagnostic.line = includePositions.back().line;
        } else {
            m_Diagnostic.file = path;
            m_Diagnostic.line = m_Parser.GetErrorLine();
        }
        m_Diagnostic.message = m_Parser.GetErrorText();
        RUNIC_LOG_ERROR("RUNIC: shader compiler: SHADER ERROR: {}\n   at: ({}:{})", m_Diagnostic.message,
                        m_Diagnostic.file, m_Diagnostic.line);
        return err;
    }
    m_Diagnostic = ShaderDiagnostic{};

    outGenCode.defines.clear();
    outGenCode.code.clear();
    for (int i = 0; i < STAGE_MAX; i++) {
        outGenCode.stageGlobals[i] = std::string();
    }
    outGenCode.usesFragmentTime = false;
    outGenCode.usesVertexTime = false;
    outGenCode.usesGlobalTextures = false;
    outGenCode.usesScreenTextureMipmaps = false;
    outGenCode.usesScreenTexture = false;
    outGenCode.usesDepthTexture = false;
    outGenCode.usesNormalRoughnessTexture = false;

    m_UsedNameDefines.clear();
    m_UsedRmodeDefines.clear();
    m_UsedSmodeDefines.clear();
    m_UsedFlagPointers.clear();
    m_FragmentVaryings.clear();

    m_Shader = m_Parser.GetShader();
    m_Function = nullptr;
    // Return value only relevant within nested calls.
    static_cast<void>(DumpNodeCode(m_Shader, kTopLevel, outGenCode, *actions, m_Actions, false));

    return ShaderStatus::Ok;
}

void ShaderCompiler::Initialize(DefaultIdentifierActions actions) {
    m_Actions = actions;

    m_TimeName = "TIME";

    std::list<std::string> funcList;

    ShaderLanguage::GetBuiltinFuncs(&funcList);

    for (const std::string &E : funcList) {
        m_InternalFunctions.insert(E);
    }
    m_TextureFunctions.insert("texture");
    m_TextureFunctions.insert("textureProj");
    m_TextureFunctions.insert("textureLod");
    m_TextureFunctions.insert("textureProjLod");
    m_TextureFunctions.insert("textureGrad");
    m_TextureFunctions.insert("textureProjGrad");
    m_TextureFunctions.insert("textureGather");
    m_TextureFunctions.insert("textureSize");
    m_TextureFunctions.insert("textureQueryLod");
    m_TextureFunctions.insert("textureQueryLevels");
    m_TextureFunctions.insert("texelFetch");
}

ShaderCompiler::ShaderCompiler() {}

} // namespace Runic::Renderer::Detail
