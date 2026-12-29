/**************************************************************************/
/*  shader_language.cpp                                                   */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/shader_language.cpp; rewritten in Runic types.
#include "Shaders/ShaderLanguage.hpp"

#include "Shaders/ShaderStrings.hpp"
#include "Shaders/ShaderTypes.hpp"
#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <map>

namespace Runic::Renderer::Detail {

#define HAS_WARNING(flag) (m_WarningFlags & flag)

namespace {

// The components of a vector in constant folding (Godot uses its Vector2, Vector3 and Vector4).
struct FoldVector {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
    float w = 0.0F;
};

// Where the editor's cursor is, for completion (Godot marks it with U+FFFF; in UTF-8 text the byte
// 0xFF never occurs).
constexpr char kCompletionCursor = '\xFF';
// The end of the 7-bit ASCII range, the characters the suffix table covers.
constexpr unsigned char kAsciiEnd = 0x7F;

// A hint_range's step, and the step when the shader gives none.
constexpr int kHintRangeStep = 2;
constexpr float kDefaultIntHintStep = 1.0F;
constexpr float kDefaultFloatHintStep = 0.001F;

// The functions of a shader mode's table whose built-ins every function sees: the global variables (TIME) and the
// constants (PI, TAU, E).
constexpr const char *kGlobalFunction = "global";
constexpr const char *kConstantsFunction = "constants";

#if RUNIC_DEVELOPMENT_BUILD
// A render or stencil mode with options is named "<mode>_<option>".
constexpr const char *kModeOptionSeparator = "_";
// A call's opening parenthesis: completion appends it to a function's name, and a hint's text has its arguments after
// it.
constexpr char kArgumentsOpen = '(';
// Around the argument at the cursor in a call hint (Godot's U+FFFF, the cursor's own mark; here the same byte 0xFF).
constexpr char kCallHintArgumentMark = kCompletionCursor;
// The end of a built-in function's out arguments in its row (Godot's -1).
constexpr int kOutArgumentsEnd = -1;
// The components a swizzle may name, by vector size.
constexpr int kVec2Components = 2;
constexpr int kVec3Components = 3;
constexpr int kVec4Components = 4;
// The hints completion offers after a uniform's colon, as Godot writes them (data rows, as the keyword table's).
constexpr const char *kSourceColorHint = "source_color";
constexpr const char *kColorConversionDisabledHint = "color_conversion_disabled";
constexpr const char *kIntRangeHintText = "hint_range(0, 100, 1)";
constexpr const char *kIntEnumHintText = "hint_enum(\"Zero\", \"One\", \"Two\")";
constexpr const char *kFloatRangeHintText = "hint_range(0.0, 1.0, 0.1)";
constexpr const char *kFilterHints[] = {"filter_linear",  "filter_linear_mipmap",  "filter_linear_mipmap_anisotropic",
                                        "filter_nearest", "filter_nearest_mipmap", "filter_nearest_mipmap_anisotropic"};
constexpr const char *kRepeatHints[] = {"repeat_enable", "repeat_disable"};
constexpr const char *kSamplerHints[] = {"hint_anisotropy",
                                         "hint_default_black",
                                         "hint_default_white",
                                         "hint_default_transparent",
                                         "hint_normal",
                                         "hint_roughness_a",
                                         "hint_roughness_b",
                                         "hint_roughness_g",
                                         "hint_roughness_gray",
                                         "hint_roughness_normal",
                                         "hint_roughness_r",
                                         "hint_screen_texture",
                                         "hint_normal_roughness_texture",
                                         "hint_depth_texture",
                                         "hint_blit_source0",
                                         "hint_blit_source1",
                                         "hint_blit_source2",
                                         "hint_blit_source3",
                                         kSourceColorHint};
constexpr const char *kInstanceIndexHint = "instance_index";
constexpr const char *kInstanceIndexHintText = "instance_index(0)";
constexpr const char *kNoStorageHint = "no_storage";
constexpr const char *kNoEditorHint = "no_editor";
#endif // RUNIC_DEVELOPMENT_BUILD

char CharLowercase(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

} // namespace


std::string ShaderLanguage::GetOperatorText(Operator op) {
    static const char *opNames[OP_MAX] = {
        "==", "!=",  "<",   "<=", ">",  ">=", "&&",        "||",    "!",    "-",  "+",
        "-",  "*",   "/",   "%",  "<<", ">>", "=",         "+=",    "-=",   "*=", "/=",
        "%=", "<<=", ">>=", "&=", "|=", "^=", "&",         "|",     "^",    "~",  "++",
        "--", "?",   ":",   "++", "--", "()", "construct", "index", "empty"};

    return opNames[op];
}

const char *ShaderLanguage::m_TokenNames[TK_MAX] = {
    "EMPTY",
    "IDENTIFIER",
    "TRUE",
    "FALSE",
    "FLOAT_CONSTANT",
    "INT_CONSTANT",
    "UINT_CONSTANT",
    "STRING_CONSTANT",
    "TYPE_VOID",
    "TYPE_BOOL",
    "TYPE_BVEC2",
    "TYPE_BVEC3",
    "TYPE_BVEC4",
    "TYPE_INT",
    "TYPE_IVEC2",
    "TYPE_IVEC3",
    "TYPE_IVEC4",
    "TYPE_UINT",
    "TYPE_UVEC2",
    "TYPE_UVEC3",
    "TYPE_UVEC4",
    "TYPE_FLOAT",
    "TYPE_VEC2",
    "TYPE_VEC3",
    "TYPE_VEC4",
    "TYPE_MAT2",
    "TYPE_MAT3",
    "TYPE_MAT4",
    "TYPE_SAMPLER2D",
    "TYPE_ISAMPLER2D",
    "TYPE_USAMPLER2D",
    "TYPE_SAMPLER2DARRAY",
    "TYPE_ISAMPLER2DARRAY",
    "TYPE_USAMPLER2DARRAY",
    "TYPE_SAMPLER3D",
    "TYPE_ISAMPLER3D",
    "TYPE_USAMPLER3D",
    "TYPE_SAMPLERCUBE",
    "TYPE_SAMPLERCUBEARRAY",
    "TYPE_SAMPLEREXT",
    "INTERPOLATION_FLAT",
    "INTERPOLATION_SMOOTH",
    "CONST",
    "STRUCT",
    "PRECISION_LOW",
    "PRECISION_MID",
    "PRECISION_HIGH",
    "OP_EQUAL",
    "OP_NOT_EQUAL",
    "OP_LESS",
    "OP_LESS_EQUAL",
    "OP_GREATER",
    "OP_GREATER_EQUAL",
    "OP_AND",
    "OP_OR",
    "OP_NOT",
    "OP_ADD",
    "OP_SUB",
    "OP_MUL",
    "OP_DIV",
    "OP_MOD",
    "OP_SHIFT_LEFT",
    "OP_SHIFT_RIGHT",
    "OP_ASSIGN",
    "OP_ASSIGN_ADD",
    "OP_ASSIGN_SUB",
    "OP_ASSIGN_MUL",
    "OP_ASSIGN_DIV",
    "OP_ASSIGN_MOD",
    "OP_ASSIGN_SHIFT_LEFT",
    "OP_ASSIGN_SHIFT_RIGHT",
    "OP_ASSIGN_BIT_AND",
    "OP_ASSIGN_BIT_OR",
    "OP_ASSIGN_BIT_XOR",
    "OP_BIT_AND",
    "OP_BIT_OR",
    "OP_BIT_XOR",
    "OP_BIT_INVERT",
    "OP_INCREMENT",
    "OP_DECREMENT",
    "CF_IF",
    "CF_ELSE",
    "CF_FOR",
    "CF_WHILE",
    "CF_DO",
    "CF_SWITCH",
    "CF_CASE",
    "CF_DEFAULT",
    "CF_BREAK",
    "CF_CONTINUE",
    "CF_RETURN",
    "CF_DISCARD",
    "BRACKET_OPEN",
    "BRACKET_CLOSE",
    "CURLY_BRACKET_OPEN",
    "CURLY_BRACKET_CLOSE",
    "PARENTHESIS_OPEN",
    "PARENTHESIS_CLOSE",
    "QUESTION",
    "COMMA",
    "COLON",
    "SEMICOLON",
    "PERIOD",
    "UNIFORM",
    "UNIFORM_GROUP",
    "INSTANCE",
    "GLOBAL",
    "VARYING",
    "ARG_IN",
    "ARG_OUT",
    "ARG_INOUT",
    "RENDER_MODE",
    "HINT_DEFAULT_WHITE_TEXTURE",
    "HINT_DEFAULT_BLACK_TEXTURE",
    "HINT_DEFAULT_TRANSPARENT_TEXTURE",
    "HINT_NORMAL_TEXTURE",
    "HINT_ROUGHNESS_NORMAL_TEXTURE",
    "HINT_ROUGHNESS_R",
    "HINT_ROUGHNESS_G",
    "HINT_ROUGHNESS_B",
    "HINT_ROUGHNESS_A",
    "HINT_ROUGHNESS_GRAY",
    "HINT_ANISOTROPY_TEXTURE",
    "HINT_SOURCE_COLOR",
    "HINT_COLOR_CONVERSION_DISABLED",
    "HINT_RANGE",
    "HINT_ENUM",
    "HINT_INSTANCE_INDEX",
    "HINT_SCREEN_TEXTURE",
    "HINT_NORMAL_ROUGHNESS_TEXTURE",
    "HINT_DEPTH_TEXTURE",
    "HINT_BLIT_SOURCE0",
    "HINT_BLIT_SOURCE1",
    "HINT_BLIT_SOURCE2",
    "HINT_BLIT_SOURCE3",
    "FILTER_NEAREST",
    "FILTER_LINEAR",
    "FILTER_NEAREST_MIPMAP",
    "FILTER_LINEAR_MIPMAP",
    "FILTER_NEAREST_MIPMAP_ANISOTROPIC",
    "FILTER_LINEAR_MIPMAP_ANISOTROPIC",
    "REPEAT_ENABLE",
    "REPEAT_DISABLE",
    "NO_STORAGE",
    "NO_EDITOR",
    "SHADER_TYPE",
    "CURSOR",
    "ERROR",
    "EOF",
};

std::string ShaderLanguage::GetTokenText(Token token) {
    std::string name = m_TokenNames[token.type];
    if (token.IsIntegerConstant() || token.type == TK_FLOAT_CONSTANT) {
        name += "" + FloatToString(token.constant) + "";
    } else if (token.type == TK_IDENTIFIER) {
        name += "" + std::string(token.text) + "";
    } else if (token.type == TK_ERROR) {
        name += "" + std::string(token.text) + "";
    }

    return name;
}

ShaderLanguage::Token ShaderLanguage::MakeToken(TokenType type, const std::string &text) {
    Token tk;
    tk.type = type;
    tk.text = text;
    tk.line = m_TkLine;
    if (tk.type == TK_ERROR) {
        SetError(text);
    }
    return tk;
}

enum ContextFlag : std::uint32_t {
    CF_UNSPECIFIED = 0U,
    CF_BLOCK = 1U,                      // "void test() { <x> }"
    CF_FUNC_DECL_PARAM_SPEC = 2U,       // "void test(<x> int param) {}"
    CF_FUNC_DECL_PARAM_TYPE = 4U,       // "void test(<x> param) {}"
    CF_IF_DECL = 8U,                    // "if(<x>) {}"
    CF_BOOLEAN = 16U,                   // "bool t = <x>;"
    CF_GLOBAL_SPACE = 32U,              // "struct", "const", "void" etc.
    CF_DATATYPE = 64U,                  // "<x> value;"
    CF_UNIFORM_TYPE = 128U,             // "uniform <x> myUniform;"
    CF_VARYING_TYPE = 256U,             // "varying <x> myVarying;"
    CF_PRECISION_MODIFIER = 512U,       // "<x> vec4 a = vec4(0.0, 1.0, 2.0, 3.0);"
    CF_INTERPOLATION_QUALIFIER = 1024U, // "varying <x> vec3 myColor;"
    CF_UNIFORM_KEYWORD = 2048U,         // "uniform"
    CF_CONST_KEYWORD = 4096U,           // "const"
    CF_UNIFORM_QUALIFIER = 8192U,       // "<x> uniform float t;"
    CF_SHADER_TYPE = 16384U,            // "shader_type"
};

const std::uint32_t KCF_DATATYPE =
    CF_BLOCK | CF_GLOBAL_SPACE | CF_DATATYPE | CF_FUNC_DECL_PARAM_TYPE | CF_UNIFORM_TYPE;
const std::uint32_t KCF_SAMPLER_DATATYPE = CF_FUNC_DECL_PARAM_TYPE | CF_UNIFORM_TYPE;

const ShaderLanguage::KeyWord ShaderLanguage::m_KeywordList[] = {
    {TK_TRUE, "true", CF_BLOCK | CF_IF_DECL | CF_BOOLEAN, {}, {}},
    {TK_FALSE, "false", CF_BLOCK | CF_IF_DECL | CF_BOOLEAN, {}, {}},

    // data types

    {TK_TYPE_VOID, "void", CF_GLOBAL_SPACE, {}, {}},
    {TK_TYPE_BOOL, "bool", KCF_DATATYPE, {}, {}},
    {TK_TYPE_BVEC2, "bvec2", KCF_DATATYPE, {}, {}},
    {TK_TYPE_BVEC3, "bvec3", KCF_DATATYPE, {}, {}},
    {TK_TYPE_BVEC4, "bvec4", KCF_DATATYPE, {}, {}},
    {TK_TYPE_INT, "int", KCF_DATATYPE, {}, {}},
    {TK_TYPE_IVEC2, "ivec2", KCF_DATATYPE, {}, {}},
    {TK_TYPE_IVEC3, "ivec3", KCF_DATATYPE, {}, {}},
    {TK_TYPE_IVEC4, "ivec4", KCF_DATATYPE, {}, {}},
    {TK_TYPE_UINT, "uint", KCF_DATATYPE, {}, {}},
    {TK_TYPE_UVEC2, "uvec2", KCF_DATATYPE, {}, {}},
    {TK_TYPE_UVEC3, "uvec3", KCF_DATATYPE, {}, {}},
    {TK_TYPE_UVEC4, "uvec4", KCF_DATATYPE, {}, {}},
    {TK_TYPE_FLOAT, "float", KCF_DATATYPE | CF_VARYING_TYPE, {}, {}},
    {TK_TYPE_VEC2, "vec2", KCF_DATATYPE | CF_VARYING_TYPE, {}, {}},
    {TK_TYPE_VEC3, "vec3", KCF_DATATYPE | CF_VARYING_TYPE, {}, {}},
    {TK_TYPE_VEC4, "vec4", KCF_DATATYPE | CF_VARYING_TYPE, {}, {}},
    {TK_TYPE_MAT2, "mat2", KCF_DATATYPE | CF_VARYING_TYPE, {}, {}},
    {TK_TYPE_MAT3, "mat3", KCF_DATATYPE | CF_VARYING_TYPE, {}, {}},
    {TK_TYPE_MAT4, "mat4", KCF_DATATYPE | CF_VARYING_TYPE, {}, {}},
    {TK_TYPE_SAMPLER2D, "sampler2D", KCF_SAMPLER_DATATYPE, {}, {}},
    {TK_TYPE_ISAMPLER2D, "isampler2D", KCF_SAMPLER_DATATYPE, {}, {}},
    {TK_TYPE_USAMPLER2D, "usampler2D", KCF_SAMPLER_DATATYPE, {}, {}},
    {TK_TYPE_SAMPLER2DARRAY, "sampler2DArray", KCF_SAMPLER_DATATYPE, {}, {}},
    {TK_TYPE_ISAMPLER2DARRAY, "isampler2DArray", KCF_SAMPLER_DATATYPE, {}, {}},
    {TK_TYPE_USAMPLER2DARRAY, "usampler2DArray", KCF_SAMPLER_DATATYPE, {}, {}},
    {TK_TYPE_SAMPLER3D, "sampler3D", KCF_SAMPLER_DATATYPE, {}, {}},
    {TK_TYPE_ISAMPLER3D, "isampler3D", KCF_SAMPLER_DATATYPE, {}, {}},
    {TK_TYPE_USAMPLER3D, "usampler3D", KCF_SAMPLER_DATATYPE, {}, {}},
    {TK_TYPE_SAMPLERCUBE, "samplerCube", KCF_SAMPLER_DATATYPE, {}, {}},
    {TK_TYPE_SAMPLERCUBEARRAY, "samplerCubeArray", KCF_SAMPLER_DATATYPE, {}, {}},
    {TK_TYPE_SAMPLEREXT, "samplerExternalOES", KCF_SAMPLER_DATATYPE, {}, {}},

    // interpolation qualifiers

    {TK_INTERPOLATION_FLAT, "flat", CF_INTERPOLATION_QUALIFIER, {}, {}},
    {TK_INTERPOLATION_SMOOTH, "smooth", CF_INTERPOLATION_QUALIFIER, {}, {}},

    // precision modifiers

    {TK_PRECISION_LOW, "lowp", CF_BLOCK | CF_PRECISION_MODIFIER, {}, {}},
    {TK_PRECISION_MID, "mediump", CF_BLOCK | CF_PRECISION_MODIFIER, {}, {}},
    {TK_PRECISION_HIGH, "highp", CF_BLOCK | CF_PRECISION_MODIFIER, {}, {}},

    // global space keywords

    {TK_UNIFORM, "uniform", CF_GLOBAL_SPACE | CF_UNIFORM_KEYWORD, {}, {}},
    {TK_UNIFORM_GROUP, "group_uniforms", CF_GLOBAL_SPACE, {}, {}},
    {TK_VARYING, "varying", CF_GLOBAL_SPACE, {"particles", "sky", "fog"}, {}},
    {TK_CONST, "const", CF_BLOCK | CF_GLOBAL_SPACE | CF_CONST_KEYWORD, {}, {}},
    {TK_STRUCT, "struct", CF_GLOBAL_SPACE, {}, {}},
    {TK_SHADER_TYPE, "shader_type", CF_SHADER_TYPE, {}, {}},
    {TK_RENDER_MODE, "render_mode", CF_GLOBAL_SPACE, {}, {}},
    {TK_STENCIL_MODE, "stencil_mode", CF_GLOBAL_SPACE, {}, {}},

    // uniform qualifiers

    {TK_INSTANCE, "instance", CF_GLOBAL_SPACE | CF_UNIFORM_QUALIFIER, {}, {}},
    {TK_GLOBAL, "global", CF_GLOBAL_SPACE | CF_UNIFORM_QUALIFIER, {}, {}},

    // block keywords

    {TK_CF_IF, "if", CF_BLOCK, {}, {}},
    {TK_CF_ELSE, "else", CF_BLOCK, {}, {}},
    {TK_CF_FOR, "for", CF_BLOCK, {}, {}},
    {TK_CF_WHILE, "while", CF_BLOCK, {}, {}},
    {TK_CF_DO, "do", CF_BLOCK, {}, {}},
    {TK_CF_SWITCH, "switch", CF_BLOCK, {}, {}},
    {TK_CF_CASE, "case", CF_BLOCK, {}, {}},
    {TK_CF_DEFAULT, "default", CF_BLOCK, {}, {}},
    {TK_CF_BREAK, "break", CF_BLOCK, {}, {}},
    {TK_CF_CONTINUE, "continue", CF_BLOCK, {}, {}},
    {TK_CF_RETURN, "return", CF_BLOCK, {}, {}},
    {TK_CF_DISCARD, "discard", CF_BLOCK, {"particles", "sky", "fog"}, {"vertex"}},

    // function specifier keywords

    {TK_ARG_IN, "in", CF_FUNC_DECL_PARAM_SPEC, {}, {}},
    {TK_ARG_OUT, "out", CF_FUNC_DECL_PARAM_SPEC, {}, {}},
    {TK_ARG_INOUT, "inout", CF_FUNC_DECL_PARAM_SPEC, {}, {}},

    // hints

    {TK_HINT_SOURCE_COLOR, "source_color", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_COLOR_CONVERSION_DISABLED, "color_conversion_disabled", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_RANGE, "hint_range", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_ENUM, "hint_enum", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_INSTANCE_INDEX, "instance_index", CF_UNSPECIFIED, {}, {}},

    // sampler hints

    {TK_HINT_NORMAL_TEXTURE, "hint_normal", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_DEFAULT_WHITE_TEXTURE, "hint_default_white", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_DEFAULT_BLACK_TEXTURE, "hint_default_black", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_DEFAULT_TRANSPARENT_TEXTURE, "hint_default_transparent", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_ANISOTROPY_TEXTURE, "hint_anisotropy", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_ROUGHNESS_R, "hint_roughness_r", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_ROUGHNESS_G, "hint_roughness_g", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_ROUGHNESS_B, "hint_roughness_b", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_ROUGHNESS_A, "hint_roughness_a", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_ROUGHNESS_NORMAL_TEXTURE, "hint_roughness_normal", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_ROUGHNESS_GRAY, "hint_roughness_gray", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_SCREEN_TEXTURE, "hint_screen_texture", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_NORMAL_ROUGHNESS_TEXTURE, "hint_normal_roughness_texture", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_DEPTH_TEXTURE, "hint_depth_texture", CF_UNSPECIFIED, {}, {}},

    {TK_HINT_BLIT_SOURCE0, "hint_blit_source0", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_BLIT_SOURCE1, "hint_blit_source1", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_BLIT_SOURCE2, "hint_blit_source2", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_BLIT_SOURCE3, "hint_blit_source3", CF_UNSPECIFIED, {}, {}},

    {TK_FILTER_NEAREST, "filter_nearest", CF_UNSPECIFIED, {}, {}},
    {TK_FILTER_LINEAR, "filter_linear", CF_UNSPECIFIED, {}, {}},
    {TK_FILTER_NEAREST_MIPMAP, "filter_nearest_mipmap", CF_UNSPECIFIED, {}, {}},
    {TK_FILTER_LINEAR_MIPMAP, "filter_linear_mipmap", CF_UNSPECIFIED, {}, {}},
    {TK_FILTER_NEAREST_MIPMAP_ANISOTROPIC, "filter_nearest_mipmap_anisotropic", CF_UNSPECIFIED, {}, {}},
    {TK_FILTER_LINEAR_MIPMAP_ANISOTROPIC, "filter_linear_mipmap_anisotropic", CF_UNSPECIFIED, {}, {}},
    {TK_REPEAT_ENABLE, "repeat_enable", CF_UNSPECIFIED, {}, {}},
    {TK_REPEAT_DISABLE, "repeat_disable", CF_UNSPECIFIED, {}, {}},

    // usage flags

    {TK_HINT_NO_STORAGE, "no_storage", CF_UNSPECIFIED, {}, {}},
    {TK_HINT_NO_EDITOR, "no_editor", CF_UNSPECIFIED, {}, {}},

    {TK_ERROR, nullptr, CF_UNSPECIFIED, {}, {}}};

ShaderLanguage::Token ShaderLanguage::GetToken() {
#define GETCHAR(mIdx) (((m_CharIdx + mIdx) < std::ssize(m_Code)) ? m_Code[m_CharIdx + mIdx] : char(0))

    while (true) {
        m_CharIdx++;
        switch (GETCHAR(-1)) {
        case 0:
            return MakeToken(TK_EOF);
        case kCompletionCursor:
            return MakeToken(TK_CURSOR); // for completion
        case '\t':
        case '\r':
        case ' ':
            continue;
        case '\n':
            m_TkLine++;
            continue;
        case '/': {
            switch (GETCHAR(0)) {
            case '*': { // block comment

                m_CharIdx++;
                while (true) {
                    if (GETCHAR(0) == 0) {
                        return MakeToken(TK_EOF);
                    }
                    if (GETCHAR(0) == '*' && GETCHAR(1) == '/') {
                        m_CharIdx += 2;
                        break;
                    } else if (GETCHAR(0) == '\n') {
                        m_TkLine++;
                    }

                    m_CharIdx++;
                }

            } break;
            case '/': { // line comment skip

                while (true) {
                    if (GETCHAR(0) == '\n') {
                        m_TkLine++;
                        m_CharIdx++;
                        break;
                    }
                    if (GETCHAR(0) == 0) {
                        return MakeToken(TK_EOF);
                    }
                    m_CharIdx++;
                }

            } break;
            case '=': { // diveq

                m_CharIdx++;
                return MakeToken(TK_OP_ASSIGN_DIV);

            } break;
            default:
                return MakeToken(TK_OP_DIV);
            }

            continue; // a comment, continue to next token
        } break;
        case '=': {
            if (GETCHAR(0) == '=') {
                m_CharIdx++;
                return MakeToken(TK_OP_EQUAL);
            }

            return MakeToken(TK_OP_ASSIGN);

        } break;
        case '<': {
            if (GETCHAR(0) == '=') {
                m_CharIdx++;
                return MakeToken(TK_OP_LESS_EQUAL);
            } else if (GETCHAR(0) == '<') {
                m_CharIdx++;
                if (GETCHAR(0) == '=') {
                    m_CharIdx++;
                    return MakeToken(TK_OP_ASSIGN_SHIFT_LEFT);
                }

                return MakeToken(TK_OP_SHIFT_LEFT);
            }

            return MakeToken(TK_OP_LESS);

        } break;
        case '>': {
            if (GETCHAR(0) == '=') {
                m_CharIdx++;
                return MakeToken(TK_OP_GREATER_EQUAL);
            } else if (GETCHAR(0) == '>') {
                m_CharIdx++;
                if (GETCHAR(0) == '=') {
                    m_CharIdx++;
                    return MakeToken(TK_OP_ASSIGN_SHIFT_RIGHT);
                }

                return MakeToken(TK_OP_SHIFT_RIGHT);
            }

            return MakeToken(TK_OP_GREATER);

        } break;
        case '!': {
            if (GETCHAR(0) == '=') {
                m_CharIdx++;
                return MakeToken(TK_OP_NOT_EQUAL);
            }

            return MakeToken(TK_OP_NOT);

        } break;
        case '"': {
            std::string content = "";
            bool previousBackslash = false;

            while (true) {
                bool ended = false;
                char c = GETCHAR(0);
                if (c == 0) {
                    return MakeToken(TK_ERROR, "EOF reached before string termination.");
                }
                switch (c) {
                case '"': {
                    if (previousBackslash) {
                        content += '"';
                        previousBackslash = false;
                    } else {
                        ended = true;
                    }
                    break;
                }
                case '\\': {
                    if (previousBackslash) {
                        content += '\\';
                    }
                    previousBackslash = !previousBackslash;
                    break;
                }
                case '\n': {
                    return MakeToken(TK_ERROR, "Unexpected end of string.");
                }
                default: {
                    if (!previousBackslash) {
                        content += c;
                    } else {
                        return MakeToken(TK_ERROR,
                                         "Only \\\" and \\\\ escape characters supported.");
                    }
                    break;
                }
                }

                m_CharIdx++;
                if (ended) {
                    break;
                }
            }

            return MakeToken(TK_STRING_CONSTANT, content);
        } break;
        // case '\'' //string - no strings in shader
        case '{':
            return MakeToken(TK_CURLY_BRACKET_OPEN);
        case '}':
            return MakeToken(TK_CURLY_BRACKET_CLOSE);
        case '[':
            return MakeToken(TK_BRACKET_OPEN);
        case ']':
            return MakeToken(TK_BRACKET_CLOSE);
        case '(':
            return MakeToken(TK_PARENTHESIS_OPEN);
        case ')':
            return MakeToken(TK_PARENTHESIS_CLOSE);
        case ',':
            return MakeToken(TK_COMMA);
        case ';':
            return MakeToken(TK_SEMICOLON);
        case '?':
            return MakeToken(TK_QUESTION);
        case ':':
            return MakeToken(TK_COLON);
        case '^':
            if (GETCHAR(0) == '=') {
                m_CharIdx++;
                return MakeToken(TK_OP_ASSIGN_BIT_XOR);
            }
            return MakeToken(TK_OP_BIT_XOR);
        case '~':
            return MakeToken(TK_OP_BIT_INVERT);
        case '&': {
            if (GETCHAR(0) == '=') {
                m_CharIdx++;
                return MakeToken(TK_OP_ASSIGN_BIT_AND);
            } else if (GETCHAR(0) == '&') {
                m_CharIdx++;
                return MakeToken(TK_OP_AND);
            }
            return MakeToken(TK_OP_BIT_AND);
        } break;
        case '|': {
            if (GETCHAR(0) == '=') {
                m_CharIdx++;
                return MakeToken(TK_OP_ASSIGN_BIT_OR);
            } else if (GETCHAR(0) == '|') {
                m_CharIdx++;
                return MakeToken(TK_OP_OR);
            }
            return MakeToken(TK_OP_BIT_OR);

        } break;
        case '*': {
            if (GETCHAR(0) == '=') {
                m_CharIdx++;
                return MakeToken(TK_OP_ASSIGN_MUL);
            }
            return MakeToken(TK_OP_MUL);
        } break;
        case '+': {
            if (GETCHAR(0) == '=') {
                m_CharIdx++;
                return MakeToken(TK_OP_ASSIGN_ADD);
            } else if (GETCHAR(0) == '+') {
                m_CharIdx++;
                return MakeToken(TK_OP_INCREMENT);
            }

            return MakeToken(TK_OP_ADD);
        } break;
        case '-': {
            if (GETCHAR(0) == '=') {
                m_CharIdx++;
                return MakeToken(TK_OP_ASSIGN_SUB);
            } else if (GETCHAR(0) == '-') {
                m_CharIdx++;
                return MakeToken(TK_OP_DECREMENT);
            }

            return MakeToken(TK_OP_SUB);
        } break;
        case '%': {
            if (GETCHAR(0) == '=') {
                m_CharIdx++;
                return MakeToken(TK_OP_ASSIGN_MOD);
            }

            return MakeToken(TK_OP_MOD);
        } break;
        case '@': {
            if (GETCHAR(0) == '@' && GETCHAR(1) == '>') {
                m_CharIdx += 2;

                std::vector<char> incp;
                while (GETCHAR(0) != '\n') {
                    incp.push_back(GETCHAR(0));
                    m_CharIdx++;
                }
                incp.push_back(0); // Zero end it.
                std::string includePath(incp.data());
                m_IncludePositions[m_IncludePositions.size() - 1].line = m_TkLine;

                std::string marker = ">>" + includePath;
                if (!m_IncludeMarkersHandled.contains(marker)) {
                    m_IncludeMarkersHandled.insert(marker);

                    FilePosition fp;
                    fp.file = includePath;
                    fp.line = 0;
                    m_TkLine = 0;
                    m_IncludePositions.push_back(fp);
                }

            } else if (GETCHAR(0) == '@' && GETCHAR(1) == '<') {
                m_CharIdx += 2;

                std::vector<char> incp;
                while (GETCHAR(0) != '\n') {
                    incp.push_back(GETCHAR(0));
                    m_CharIdx++;
                }
                incp.push_back(0); // Zero end it.
                std::string includePath(incp.data());

                std::string marker = "<<" + includePath;
                if (!m_IncludeMarkersHandled.contains(marker)) {
                    m_IncludeMarkersHandled.insert(marker);

                    if (std::ssize(m_IncludePositions) == 1) {
                        return MakeToken(
                            TK_ERROR, "Invalid include exit hint @@< without matching enter hint.");
                    }
                    m_IncludePositions.resize(m_IncludePositions.size() - 1); // Pop back.
                }

                m_TkLine =
                    m_IncludePositions[m_IncludePositions.size() - 1].line - 1; // Restore line.

            } else {
                return MakeToken(TK_ERROR, "Invalid include enter/exit hint token (@@> and @@<)");
            }
        } break;
        default: {
            m_CharIdx--; // go back one, since we have no idea what this is

            if (IsDigit(GETCHAR(0)) || (GETCHAR(0) == '.' && IsDigit(GETCHAR(1)))) {
                // parse number
                bool hexaFound = false;
                bool periodFound = false;
                bool exponentFound = false;
                bool floatSuffixFound = false;
                bool uintSuffixFound = false;
                bool endSuffixFound = false;

                enum {
                    CASE_ALL,
                    CASE_HEXA_PERIOD,
                    CASE_EXPONENT,
                    CASE_SIGN_AFTER_EXPONENT,
                    CASE_NONE,
                    CASE_MAX,
                } lutCase = CASE_ALL;

                static bool suffixLut[CASE_MAX][127];

                if (!m_IsConstSuffixLutInitialized) {
                    m_IsConstSuffixLutInitialized = true;

                    for (int i = 0; i < 127; i++) {
                        char t = char(i);

                        suffixLut[CASE_ALL][i] = t == '.' || t == 'x' || t == 'e' || t == 'f' ||
                                                 t == 'u' || t == '-' || t == '+';
                        suffixLut[CASE_HEXA_PERIOD][i] = t == 'e' || t == 'f' || t == 'u';
                        suffixLut[CASE_EXPONENT][i] = t == 'f' || t == '-' || t == '+';
                        suffixLut[CASE_SIGN_AFTER_EXPONENT][i] = t == 'f';
                        suffixLut[CASE_NONE][i] = false;
                    }
                }

                std::string str;
                int i = 0;
                bool digitAfterExp = false;

                while (true) {
                    const char symbol = CharLowercase(GETCHAR(i));
                    bool error = false;

                    if (IsDigit(symbol)) {
                        if (exponentFound) {
                            digitAfterExp = true;
                        }
                        if (endSuffixFound) {
                            error = true;
                        }
                    } else {
                        if (static_cast<unsigned char>(symbol) < kAsciiEnd &&
                            suffixLut[lutCase][static_cast<unsigned char>(symbol)]) {
                            if (symbol == 'x') {
                                hexaFound = true;
                                lutCase = CASE_HEXA_PERIOD;
                            } else if (symbol == '.') {
                                periodFound = true;
                                lutCase = CASE_HEXA_PERIOD;
                            } else if (symbol == 'e' && !hexaFound) {
                                exponentFound = true;
                                lutCase = CASE_EXPONENT;
                            } else if (symbol == 'f' && !hexaFound) {
                                if (!periodFound && !exponentFound) {
                                    error = true;
                                }
                                floatSuffixFound = true;
                                endSuffixFound = true;
                                lutCase = CASE_NONE;
                            } else if (symbol == 'u') {
                                uintSuffixFound = true;
                                endSuffixFound = true;
                                lutCase = CASE_NONE;
                            } else if (symbol == '-' || symbol == '+') {
                                if (exponentFound) {
                                    lutCase = CASE_SIGN_AFTER_EXPONENT;
                                } else {
                                    break;
                                }
                            }
                        } else if (!hexaFound || !IsHexDigit(symbol)) {
                            if (IsAsciiIdentifierChar(symbol)) {
                                error = true;
                            } else {
                                break;
                            }
                        }
                    }

                    if (error) {
                        if (hexaFound) {
                            return MakeToken(TK_ERROR, "Invalid (hexadecimal) numeric constant");
                        }
                        if (periodFound || exponentFound || floatSuffixFound) {
                            return MakeToken(TK_ERROR, "Invalid (float) numeric constant");
                        }
                        if (uintSuffixFound) {
                            return MakeToken(TK_ERROR,
                                             "Invalid (unsigned integer) numeric constant");
                        }
                        return MakeToken(TK_ERROR, "Invalid (integer) numeric constant");
                    }
                    str += symbol;
                    i++;
                }

                char lastChar = str[str.length() - 1];

                if (hexaFound) { // Integer (hex).
                    if (uintSuffixFound) {
                        // Strip the suffix.
                        str = str.substr(0, str.length() - 1);

                        // Compensate reading cursor position.
                        m_CharIdx += 1;
                    }
                    if (std::ssize(str) > 11 || !IsValidHexNumber(str, true)) { // > 0xFFFFFFFF
                        return MakeToken(TK_ERROR, "Invalid (hexadecimal) numeric constant");
                    }
                } else if (periodFound || exponentFound || floatSuffixFound) { // Float
                    if (exponentFound &&
                        (!digitAfterExp ||
                         (!IsDigit(lastChar) &&
                          lastChar != 'f'))) { // Checks for eg: "2E", "2E-", "2E+" and 0ef, 0e+f,
                                               // 0.0ef, 0.0e-f (exponent without digit after it).
                        return MakeToken(TK_ERROR, "Invalid (float) numeric constant");
                    }
                    if (periodFound) {
                        if (floatSuffixFound) {
                            // checks for eg "1.f" or "1.99f" notations
                            if (lastChar != 'f') {
                                return MakeToken(TK_ERROR, "Invalid (float) numeric constant");
                            }
                        } else {
                            // checks for eg. "1." or "1.99" notations
                            if (lastChar != '.' && !IsDigit(lastChar)) {
                                return MakeToken(TK_ERROR, "Invalid (float) numeric constant");
                            }
                        }
                    } else if (floatSuffixFound) {
                        // if no period found the float suffix must be the last character, like in
                        // "2f" for "2.0"
                        if (lastChar != 'f') {
                            return MakeToken(TK_ERROR, "Invalid (float) numeric constant");
                        }
                    }

                    if (floatSuffixFound) {
                        // Strip the suffix.
                        str = str.substr(0, str.length() - 1);
                        // Compensate reading cursor position.
                        m_CharIdx += 1;
                    }

                    if (!IsValidFloat(str)) {
                        return MakeToken(TK_ERROR, "Invalid (float) numeric constant");
                    }
                } else { // Integer
                    if (uintSuffixFound) {
                        // Strip the suffix.
                        str = str.substr(0, str.length() - 1);
                        // Compensate reading cursor position.
                        m_CharIdx += 1;
                    }
                    if (!IsValidInt(str)) {
                        if (uintSuffixFound) {
                            return MakeToken(TK_ERROR,
                                             "Invalid (unsigned integer) numeric constant");
                        } else {
                            return MakeToken(TK_ERROR, "Invalid (integer) numeric constant");
                        }
                    }
                }

                m_CharIdx += str.length();
                Token tk;
                if (periodFound || exponentFound || floatSuffixFound) {
                    tk.type = TK_FLOAT_CONSTANT;
                } else if (uintSuffixFound) {
                    tk.type = TK_UINT_CONSTANT;
                } else {
                    tk.type = TK_INT_CONSTANT;
                }

                if (hexaFound) {
                    tk.constant = (double)HexToInt(str);
                } else {
                    tk.constant = ToFloat(str);
                }
                tk.line = m_TkLine;

                return tk;
            }

            if (GETCHAR(0) == '.') {
                // parse period
                m_CharIdx++;
                return MakeToken(TK_PERIOD);
            }

            if (IsAsciiIdentifierChar(GETCHAR(0))) {
                // parse identifier
                std::string str;

                while (IsAsciiIdentifierChar(GETCHAR(0))) {
                    str += char(GETCHAR(0));
                    m_CharIdx++;
                }

                // see if keyword
                // should be converted to a static map
                int idx = 0;

                while (m_KeywordList[idx].text) {
                    if (str == m_KeywordList[idx].text) {
                        return MakeToken(m_KeywordList[idx].token);
                    }
                    idx++;
                }

                str = ReplaceAll(str, "dus_", "_");

                return MakeToken(TK_IDENTIFIER, str);
            }

            if (GETCHAR(0) > 32) {
                return MakeToken(TK_ERROR, "Tokenizer: Unknown character #" +
                                               std::to_string(GETCHAR(0)) + ": '" +
                                               std::string(1, GETCHAR(0)) + "'");
            } else {
                return MakeToken(TK_ERROR,
                                 "Tokenizer: Unknown character #" + std::to_string(GETCHAR(0)));
            }

        } break;
        }
    }
    RUNIC_SHADER_PRINT_ERROR("BUG");
    return Token();

#undef GETCHAR
}

bool ShaderLanguage::LookupNext(Token &outTk) {
    TkPos prePos = GetTkpos();
    int line = prePos.tkLine;
    GetToken();
    Token tk = GetToken();
    SetTkpos(prePos);
    if (tk.line == line) {
        outTk = tk;
        return true;
    }
    return false;
}

ShaderLanguage::Token ShaderLanguage::Peek() {
    TkPos prePos = GetTkpos();
    Token tk = GetToken();
    SetTkpos(prePos);
    return tk;
}

std::string ShaderLanguage::TokenDebug(const std::string &code) {
    Clear();

    m_Code = code;

    std::string output;

    Token tk = GetToken();
    while (tk.type != TK_EOF && tk.type != TK_ERROR) {
        output += std::to_string(m_TkLine) + ": " + GetTokenText(tk) + "\n";
        tk = GetToken();
    }

    return output;
}

bool ShaderLanguage::IsTokenVariableDatatype(TokenType type) {
    return (type == TK_TYPE_VOID || type == TK_TYPE_BOOL || type == TK_TYPE_BVEC2 ||
            type == TK_TYPE_BVEC3 || type == TK_TYPE_BVEC4 || type == TK_TYPE_INT ||
            type == TK_TYPE_IVEC2 || type == TK_TYPE_IVEC3 || type == TK_TYPE_IVEC4 ||
            type == TK_TYPE_UINT || type == TK_TYPE_UVEC2 || type == TK_TYPE_UVEC3 ||
            type == TK_TYPE_UVEC4 || type == TK_TYPE_FLOAT || type == TK_TYPE_VEC2 ||
            type == TK_TYPE_VEC3 || type == TK_TYPE_VEC4 || type == TK_TYPE_MAT2 ||
            type == TK_TYPE_MAT3 || type == TK_TYPE_MAT4);
}

bool ShaderLanguage::IsTokenDatatype(TokenType type) {
    return (type == TK_TYPE_VOID || type == TK_TYPE_BOOL || type == TK_TYPE_BVEC2 ||
            type == TK_TYPE_BVEC3 || type == TK_TYPE_BVEC4 || type == TK_TYPE_INT ||
            type == TK_TYPE_IVEC2 || type == TK_TYPE_IVEC3 || type == TK_TYPE_IVEC4 ||
            type == TK_TYPE_UINT || type == TK_TYPE_UVEC2 || type == TK_TYPE_UVEC3 ||
            type == TK_TYPE_UVEC4 || type == TK_TYPE_FLOAT || type == TK_TYPE_VEC2 ||
            type == TK_TYPE_VEC3 || type == TK_TYPE_VEC4 || type == TK_TYPE_MAT2 ||
            type == TK_TYPE_MAT3 || type == TK_TYPE_MAT4 || type == TK_TYPE_SAMPLER2D ||
            type == TK_TYPE_ISAMPLER2D || type == TK_TYPE_USAMPLER2D ||
            type == TK_TYPE_SAMPLER2DARRAY || type == TK_TYPE_ISAMPLER2DARRAY ||
            type == TK_TYPE_USAMPLER2DARRAY || type == TK_TYPE_SAMPLER3D ||
            type == TK_TYPE_ISAMPLER3D || type == TK_TYPE_USAMPLER3D ||
            type == TK_TYPE_SAMPLERCUBE || type == TK_TYPE_SAMPLERCUBEARRAY ||
            type == TK_TYPE_SAMPLEREXT);
}

ShaderLanguage::DataType ShaderLanguage::GetTokenDatatype(TokenType type) {
    return DataType(type - TK_TYPE_VOID);
}

bool ShaderLanguage::IsTokenInterpolation(TokenType type) {
    return (type == TK_INTERPOLATION_FLAT || type == TK_INTERPOLATION_SMOOTH);
}

ShaderLanguage::DataInterpolation ShaderLanguage::GetTokenInterpolation(TokenType type) {
    if (type == TK_INTERPOLATION_FLAT) {
        return INTERPOLATION_FLAT;
    } else {
        return INTERPOLATION_SMOOTH;
    }
}

bool ShaderLanguage::IsTokenPrecision(TokenType type) {
    return (type == TK_PRECISION_LOW || type == TK_PRECISION_MID || type == TK_PRECISION_HIGH);
}

bool ShaderLanguage::IsTokenArgQual(TokenType type) {
    return (type == TK_ARG_IN || type == TK_ARG_OUT || type == TK_ARG_INOUT);
}

ShaderLanguage::DataPrecision ShaderLanguage::GetTokenPrecision(TokenType type) {
    if (type == TK_PRECISION_LOW) {
        return PRECISION_LOWP;
    } else if (type == TK_PRECISION_HIGH) {
        return PRECISION_HIGHP;
    } else {
        return PRECISION_MEDIUMP;
    }
}

std::string ShaderLanguage::GetPrecisionName(DataPrecision type) {
    switch (type) {
    case PRECISION_LOWP:
        return "lowp";
    case PRECISION_MEDIUMP:
        return "mediump";
    case PRECISION_HIGHP:
        return "highp";
    default:
        break;
    }
    return "";
}

std::string ShaderLanguage::GetInterpolationName(DataInterpolation interpolation) {
    switch (interpolation) {
    case INTERPOLATION_FLAT:
        return "flat";
    case INTERPOLATION_SMOOTH:
        return "smooth";
    default:
        break;
    }
    return "";
}

std::string ShaderLanguage::GetDatatypeName(DataType type) {
    switch (type) {
    case TYPE_VOID:
        return "void";
    case TYPE_BOOL:
        return "bool";
    case TYPE_BVEC2:
        return "bvec2";
    case TYPE_BVEC3:
        return "bvec3";
    case TYPE_BVEC4:
        return "bvec4";
    case TYPE_INT:
        return "int";
    case TYPE_IVEC2:
        return "ivec2";
    case TYPE_IVEC3:
        return "ivec3";
    case TYPE_IVEC4:
        return "ivec4";
    case TYPE_UINT:
        return "uint";
    case TYPE_UVEC2:
        return "uvec2";
    case TYPE_UVEC3:
        return "uvec3";
    case TYPE_UVEC4:
        return "uvec4";
    case TYPE_FLOAT:
        return "float";
    case TYPE_VEC2:
        return "vec2";
    case TYPE_VEC3:
        return "vec3";
    case TYPE_VEC4:
        return "vec4";
    case TYPE_MAT2:
        return "mat2";
    case TYPE_MAT3:
        return "mat3";
    case TYPE_MAT4:
        return "mat4";
    case TYPE_SAMPLER2D:
        return "sampler2D";
    case TYPE_ISAMPLER2D:
        return "isampler2D";
    case TYPE_USAMPLER2D:
        return "usampler2D";
    case TYPE_SAMPLER2DARRAY:
        return "sampler2DArray";
    case TYPE_ISAMPLER2DARRAY:
        return "isampler2DArray";
    case TYPE_USAMPLER2DARRAY:
        return "usampler2DArray";
    case TYPE_SAMPLER3D:
        return "sampler3D";
    case TYPE_ISAMPLER3D:
        return "isampler3D";
    case TYPE_USAMPLER3D:
        return "usampler3D";
    case TYPE_SAMPLERCUBE:
        return "samplerCube";
    case TYPE_SAMPLERCUBEARRAY:
        return "samplerCubeArray";
    case TYPE_SAMPLEREXT:
        return "samplerExternalOES";
    case TYPE_STRUCT:
        return "struct";
    case TYPE_MAX:
        return "invalid";
    }

    return "";
}

std::string ShaderLanguage::GetUniformHintName(ShaderNode::Uniform::Hint hint) {
    std::string result;
    switch (hint) {
    case ShaderNode::Uniform::HINT_RANGE: {
        result = "hint_range";
    } break;
    case ShaderNode::Uniform::HINT_ENUM: {
        result = "hint_enum";
    } break;
    case ShaderNode::Uniform::HINT_SOURCE_COLOR: {
        result = "source_color";
    } break;
    case ShaderNode::Uniform::HINT_COLOR_CONVERSION_DISABLED: {
        result = "color_conversion_disabled";
    } break;
    case ShaderNode::Uniform::HINT_NORMAL: {
        result = "hint_normal";
    } break;
    case ShaderNode::Uniform::HINT_ROUGHNESS_NORMAL: {
        result = "hint_roughness_normal";
    } break;
    case ShaderNode::Uniform::HINT_ROUGHNESS_R: {
        result = "hint_roughness_r";
    } break;
    case ShaderNode::Uniform::HINT_ROUGHNESS_G: {
        result = "hint_roughness_g";
    } break;
    case ShaderNode::Uniform::HINT_ROUGHNESS_B: {
        result = "hint_roughness_b";
    } break;
    case ShaderNode::Uniform::HINT_ROUGHNESS_A: {
        result = "hint_roughness_a";
    } break;
    case ShaderNode::Uniform::HINT_ROUGHNESS_GRAY: {
        result = "hint_roughness_gray";
    } break;
    case ShaderNode::Uniform::HINT_DEFAULT_BLACK: {
        result = "hint_default_black";
    } break;
    case ShaderNode::Uniform::HINT_DEFAULT_WHITE: {
        result = "hint_default_white";
    } break;
    case ShaderNode::Uniform::HINT_DEFAULT_TRANSPARENT: {
        result = "hint_default_transparent";
    } break;
    case ShaderNode::Uniform::HINT_ANISOTROPY: {
        result = "hint_anisotropy";
    } break;
    case ShaderNode::Uniform::HINT_SCREEN_TEXTURE: {
        result = "hint_screen_texture";
    } break;
    case ShaderNode::Uniform::HINT_NORMAL_ROUGHNESS_TEXTURE: {
        result = "hint_normal_roughness_texture";
    } break;
    case ShaderNode::Uniform::HINT_DEPTH_TEXTURE: {
        result = "hint_depth_texture";
    } break;
    case ShaderNode::Uniform::HINT_BLIT_SOURCE0: {
        result = "hint_blit_source0";
    } break;
    case ShaderNode::Uniform::HINT_BLIT_SOURCE1: {
        result = "hint_blit_source1";
    } break;
    case ShaderNode::Uniform::HINT_BLIT_SOURCE2: {
        result = "hint_blit_source2";
    } break;
    case ShaderNode::Uniform::HINT_BLIT_SOURCE3: {
        result = "hint_blit_source3";
    } break;
    default:
        break;
    }
    return result;
}

std::string ShaderLanguage::GetTextureFilterName(TextureFilter filter) {
    std::string result;
    switch (filter) {
    case FILTER_NEAREST: {
        result = "filter_nearest";
    } break;
    case FILTER_LINEAR: {
        result = "filter_linear";
    } break;
    case FILTER_NEAREST_MIPMAP: {
        result = "filter_nearest_mipmap";
    } break;
    case FILTER_LINEAR_MIPMAP: {
        result = "filter_linear_mipmap";
    } break;
    case FILTER_NEAREST_MIPMAP_ANISOTROPIC: {
        result = "filter_nearest_mipmap_anisotropic";
    } break;
    case FILTER_LINEAR_MIPMAP_ANISOTROPIC: {
        result = "filter_linear_mipmap_anisotropic";
    } break;
    default: {
    } break;
    }
    return result;
}

std::string ShaderLanguage::GetTextureRepeatName(TextureRepeat repeat) {
    std::string result;
    switch (repeat) {
    case REPEAT_DISABLE: {
        result = "repeat_disable";
    } break;
    case REPEAT_ENABLE: {
        result = "repeat_enable";
    } break;
    default: {
    } break;
    }
    return result;
}

std::string ShaderLanguage::GetUnsetPropertyUsageName(PropertyUsageFlags usage) {
    std::string result;
    switch (usage) {
    case PROPERTY_USAGE_STORAGE: {
        result = "no_storage";
    } break;
    case PROPERTY_USAGE_EDITOR: {
        result = "no_editor";
    } break;
    default: {
    } break;
    }
    return result;
}

bool ShaderLanguage::IsTokenNonvoidDatatype(TokenType type) {
    return IsTokenDatatype(type) && type != TK_TYPE_VOID;
}

void ShaderLanguage::Clear() {
    m_CurrentFunction = std::string();
    m_LastName = std::string();
    m_LastType = IDENTIFIER_MAX;
    m_CurrentUniformGroupName = "";
    m_CurrentUniformHint = ShaderNode::Uniform::HINT_NONE;
    m_CurrentUniformFilter = FILTER_DEFAULT;
    m_CurrentUniformRepeat = REPEAT_DEFAULT;
    m_CurrentUniformInstanceIndexDefined = false;
    m_CurrentPropertyUsage = PROPERTY_USAGE_DEFAULT;

    m_CompletionType = COMPLETION_NONE;
    m_CompletionBlock = nullptr;
    m_CompletionFunction = std::string();
    m_CompletionClass = TAG_GLOBAL;
    m_CompletionStruct = std::string();
    m_CompletionBase = TYPE_VOID;
    m_CompletionBaseArray = false;

    m_IncludePositions.clear();
    m_IncludePositions.push_back(FilePosition());

    m_IncludeMarkersHandled.clear();
    m_CallsInfo.clear();
    m_FunctionOverloadCount.clear();

    m_KeywordCompletionContext = CF_UNSPECIFIED;
    m_UsedConstants.clear();
    m_UsedVaryings.clear();
    m_UsedUniforms.clear();
    m_UsedFunctions.clear();
    m_UsedStructs.clear();
    m_UsedLocalVars.clear();
    m_Warnings.clear();

    m_ErrorLine = 0;
    m_TkLine = 1;
    m_CharIdx = 0;
    m_ErrorSet = false;
    m_ErrorStr = "";
    m_IsConstDecl = false;
    while (m_Nodes) {
        Node *n = m_Nodes;
        m_Nodes = m_Nodes->next;
        delete (n);
    }
}

void ShaderLanguage::ParseUsedIdentifier(const std::string &identifier, IdentifierType type,
                                         const std::string &function) {
    switch (type) {
    case IdentifierType::IDENTIFIER_CONSTANT:
        if (HAS_WARNING(ShaderWarning::UNUSED_CONSTANT_FLAG) &&
            m_UsedConstants.contains(identifier)) {
            m_UsedConstants[identifier].used = true;
        }
        break;
    case IdentifierType::IDENTIFIER_VARYING:
        if (HAS_WARNING(ShaderWarning::UNUSED_VARYING_FLAG) &&
            m_UsedVaryings.contains(identifier)) {
            if (m_Shader->varyings[identifier].stage == ShaderNode::Varying::STAGE_UNKNOWN) {
                m_UsedVaryings[identifier].used = true;
            }
        }
        break;
    case IdentifierType::IDENTIFIER_UNIFORM:
        if (HAS_WARNING(ShaderWarning::UNUSED_UNIFORM_FLAG) &&
            m_UsedUniforms.contains(identifier)) {
            m_UsedUniforms[identifier].used = true;
        }
        break;
    case IdentifierType::IDENTIFIER_FUNCTION:
        if (HAS_WARNING(ShaderWarning::UNUSED_FUNCTION_FLAG) &&
            m_UsedFunctions.contains(identifier)) {
            m_UsedFunctions[identifier].used = true;
        }
        break;
    case IdentifierType::IDENTIFIER_LOCAL_VAR:
        if (HAS_WARNING(ShaderWarning::UNUSED_LOCAL_VARIABLE_FLAG) &&
            m_UsedLocalVars.contains(function) && m_UsedLocalVars[function].contains(identifier)) {
            m_UsedLocalVars[function][identifier].used = true;
        }
        break;
    default:
        break;
    }
}

bool ShaderLanguage::FindIdentifier(const BlockNode *block, bool allowReassign,
                                    const FunctionInfo &functionInfo, const std::string &identifier,
                                    DataType *outDataType, IdentifierType *outType,
                                    bool *outIsConst, int *outArraySize, std::string *outStructName,
                                    std::vector<Scalar> *outConstantValues) {
    if (m_IsShaderInc) {
        for (int i = 0; i < SHADER_MAX; i++) {
            for (const auto &E : ShaderTypes::Get().GetFunctions(ShaderMode(i))) {
                if ((m_CurrentFunction == E.first || E.first == kGlobalFunction || E.first == kConstantsFunction) &&
                    E.second.builtIns.contains(identifier)) {
                    if (outDataType) {
                        *outDataType = E.second.builtIns.at(identifier).type;
                    }
                    if (outIsConst) {
                        *outIsConst = E.second.builtIns.at(identifier).constant;
                    }
                    if (outType) {
                        *outType = IDENTIFIER_BUILTIN_VAR;
                    }
                    return true;
                }
            }
        }
    } else {
        if (functionInfo.builtIns.contains(identifier)) {
            if (outDataType) {
                *outDataType = functionInfo.builtIns.at(identifier).type;
            }
            if (outIsConst) {
                *outIsConst = functionInfo.builtIns.at(identifier).constant;
            }
            if (outConstantValues) {
                *outConstantValues = functionInfo.builtIns.at(identifier).values;
            }
            if (outType) {
                *outType = IDENTIFIER_BUILTIN_VAR;
            }
            return true;
        }
    }

    if (functionInfo.stageFunctions.contains(identifier)) {
        if (outDataType) {
            *outDataType = functionInfo.stageFunctions.at(identifier).returnType;
        }
        if (outIsConst) {
            *outIsConst = true;
        }
        if (outType) {
            *outType = IDENTIFIER_FUNCTION;
        }
        return true;
    }

    FunctionNode *function = nullptr;

    while (block) {
        if (block->variables.contains(identifier)) {
            if (outDataType) {
                *outDataType = block->variables.at(identifier).type;
            }
            if (outIsConst) {
                *outIsConst = block->variables.at(identifier).isConst;
            }
            if (outArraySize) {
                *outArraySize = block->variables.at(identifier).arraySize;
            }
            if (outStructName) {
                *outStructName = block->variables.at(identifier).structName;
            }
            if (outConstantValues && !block->variables.at(identifier).values.empty()) {
                *outConstantValues = block->variables.at(identifier).values;
            }
            if (outType) {
                *outType = IDENTIFIER_LOCAL_VAR;
            }
            return true;
        }

        if (block->parentFunction) {
            function = block->parentFunction;
            break;
        } else {
            if (allowReassign) {
                break;
            }
            RUNIC_SHADER_FAIL_NULL_V(block->parentBlock, false);
            block = block->parentBlock;
        }
    }

    if (function) {
        for (int i = 0; i < std::ssize(function->arguments); i++) {
            if (function->arguments[i].name == identifier) {
                if (outDataType) {
                    *outDataType = function->arguments[i].type;
                }
                if (outStructName) {
                    *outStructName = function->arguments[i].structName;
                }
                if (outArraySize) {
                    *outArraySize = function->arguments[i].arraySize;
                }
                if (outIsConst) {
                    *outIsConst = function->arguments[i].isConst;
                }
                if (outType) {
                    *outType = IDENTIFIER_FUNCTION_ARGUMENT;
                }
                return true;
            }
        }
    }

    if (m_Shader->varyings.contains(identifier)) {
        if (outDataType) {
            *outDataType = m_Shader->varyings[identifier].type;
        }
        if (outArraySize) {
            *outArraySize = m_Shader->varyings[identifier].arraySize;
        }
        if (outType) {
            *outType = IDENTIFIER_VARYING;
        }
        return true;
    }

    if (m_Shader->uniforms.contains(identifier)) {
        if (outDataType) {
            *outDataType = m_Shader->uniforms[identifier].type;
        }
        if (outArraySize) {
            *outArraySize = m_Shader->uniforms[identifier].arraySize;
        }
        if (outType) {
            *outType = IDENTIFIER_UNIFORM;
        }
        return true;
    }

    if (m_Shader->constants.contains(identifier)) {
        if (outIsConst) {
            *outIsConst = true;
        }
        if (outDataType) {
            *outDataType = m_Shader->constants[identifier].type;
        }
        if (outArraySize) {
            *outArraySize = m_Shader->constants[identifier].arraySize;
        }
        if (outStructName) {
            *outStructName = m_Shader->constants[identifier].structName;
        }
        if (outConstantValues && m_Shader->constants[identifier].initializer) {
            std::vector<Scalar> values =
                GetNodeValues(block, functionInfo, m_Shader->constants[identifier].initializer);
            if (!values.empty()) {
                *outConstantValues = values;
            }
        }
        if (outType) {
            *outType = IDENTIFIER_CONSTANT;
        }
        return true;
    }

    for (int i = 0; i < std::ssize(m_Shader->vfunctions); i++) {
        if (!m_Shader->vfunctions[i].callable) {
            continue;
        }

        if (m_Shader->vfunctions[i].name == identifier) {
            if (outDataType) {
                *outDataType = m_Shader->vfunctions[i].function->returnType;
            }
            if (outArraySize) {
                *outArraySize = m_Shader->vfunctions[i].function->returnArraySize;
            }
            if (outType) {
                *outType = IDENTIFIER_FUNCTION;
            }
            return true;
        }
    }

    return false;
}

bool ShaderLanguage::ValidateOperator(const BlockNode *block, const FunctionInfo &functionInfo,
                                      OperatorNode *op, DataType *outRetType, int *outRetSize,
                                      std::string *outRetStructName) {
    bool valid = false;
    DataType retType = TYPE_VOID;
    int retSize = 0;
    std::string retStructName;

    switch (op->op) {
    case OP_EQUAL:
    case OP_NOT_EQUAL: {
        if ((!op->arguments[0]->IsIndexed() && op->arguments[0]->GetArraySize() > 0) ||
            (!op->arguments[1]->IsIndexed() && op->arguments[1]->GetArraySize() > 0)) {
            break; // don't accept arrays
        }

        DataType na = op->arguments[0]->GetDatatype();
        DataType nb = op->arguments[1]->GetDatatype();
        valid = na == nb;
        retType = TYPE_BOOL;
    } break;
    case OP_LESS:
    case OP_LESS_EQUAL:
    case OP_GREATER:
    case OP_GREATER_EQUAL: {
        if ((!op->arguments[0]->IsIndexed() && op->arguments[0]->GetArraySize() > 0) ||
            (!op->arguments[1]->IsIndexed() && op->arguments[1]->GetArraySize() > 0)) {
            break; // don't accept arrays
        }

        DataType na = op->arguments[0]->GetDatatype();
        DataType nb = op->arguments[1]->GetDatatype();

        valid = na == nb && (na == TYPE_UINT || na == TYPE_INT || na == TYPE_FLOAT);
        retType = TYPE_BOOL;

    } break;
    case OP_AND:
    case OP_OR: {
        if ((!op->arguments[0]->IsIndexed() && op->arguments[0]->GetArraySize() > 0) ||
            (!op->arguments[1]->IsIndexed() && op->arguments[1]->GetArraySize() > 0)) {
            break; // don't accept arrays
        }

        DataType na = op->arguments[0]->GetDatatype();
        DataType nb = op->arguments[1]->GetDatatype();

        valid = na == nb && na == TYPE_BOOL;
        retType = TYPE_BOOL;

    } break;
    case OP_NOT: {
        if (!op->arguments[0]->IsIndexed() && op->arguments[0]->GetArraySize() > 0) {
            break; // don't accept arrays
        }

        DataType na = op->arguments[0]->GetDatatype();
        valid = na == TYPE_BOOL;
        retType = TYPE_BOOL;

    } break;
    case OP_INCREMENT:
    case OP_DECREMENT:
    case OP_POST_INCREMENT:
    case OP_POST_DECREMENT:
    case OP_NEGATE: {
        if (!op->arguments[0]->IsIndexed() && op->arguments[0]->GetArraySize() > 0) {
            break; // don't accept arrays
        }

        DataType na = op->arguments[0]->GetDatatype();
        valid = na > TYPE_BVEC4 && na < TYPE_MAT2;
        retType = na;
    } break;
    case OP_ADD:
    case OP_SUB:
    case OP_MUL:
    case OP_DIV: {
        if ((!op->arguments[0]->IsIndexed() && op->arguments[0]->GetArraySize() > 0) ||
            (!op->arguments[1]->IsIndexed() && op->arguments[1]->GetArraySize() > 0)) {
            break; // don't accept arrays
        }

        DataType na = op->arguments[0]->GetDatatype();
        DataType nb = op->arguments[1]->GetDatatype();

        if (na > nb) {
            // make things easier;
            std::swap(na, nb);
        }

        if (na == nb) {
            valid = (na > TYPE_BVEC4 && na <= TYPE_MAT4);
            retType = na;
        } else if (na == TYPE_INT && nb == TYPE_IVEC2) {
            valid = true;
            retType = TYPE_IVEC2;
        } else if (na == TYPE_INT && nb == TYPE_IVEC3) {
            valid = true;
            retType = TYPE_IVEC3;
        } else if (na == TYPE_INT && nb == TYPE_IVEC4) {
            valid = true;
            retType = TYPE_IVEC4;
        } else if (na == TYPE_UINT && nb == TYPE_UVEC2) {
            valid = true;
            retType = TYPE_UVEC2;
        } else if (na == TYPE_UINT && nb == TYPE_UVEC3) {
            valid = true;
            retType = TYPE_UVEC3;
        } else if (na == TYPE_UINT && nb == TYPE_UVEC4) {
            valid = true;
            retType = TYPE_UVEC4;
        } else if (na == TYPE_FLOAT && nb == TYPE_VEC2) {
            valid = true;
            retType = TYPE_VEC2;
        } else if (na == TYPE_FLOAT && nb == TYPE_VEC3) {
            valid = true;
            retType = TYPE_VEC3;
        } else if (na == TYPE_FLOAT && nb == TYPE_VEC4) {
            valid = true;
            retType = TYPE_VEC4;
        } else if (na == TYPE_FLOAT && nb == TYPE_MAT2) {
            valid = true;
            retType = TYPE_MAT2;
        } else if (na == TYPE_FLOAT && nb == TYPE_MAT3) {
            valid = true;
            retType = TYPE_MAT3;
        } else if (na == TYPE_FLOAT && nb == TYPE_MAT4) {
            valid = true;
            retType = TYPE_MAT4;
        } else if (op->op == OP_MUL && na == TYPE_VEC2 && nb == TYPE_MAT2) {
            valid = true;
            retType = TYPE_VEC2;
        } else if (op->op == OP_MUL && na == TYPE_VEC3 && nb == TYPE_MAT3) {
            valid = true;
            retType = TYPE_VEC3;
        } else if (op->op == OP_MUL && na == TYPE_VEC4 && nb == TYPE_MAT4) {
            valid = true;
            retType = TYPE_VEC4;
        }
    } break;
    case OP_ASSIGN_MOD:
    case OP_MOD: {
        /*
         * The operator modulus (%) operates on signed or unsigned integers or integer vectors. The
         * operand types must both be signed or both be unsigned. The operands cannot be vectors of
         * differing size. If one operand is a scalar and the other vector, then the scalar is
         * applied component-wise to the vector, resulting in the same type as the vector. If both
         * are vectors of the same size, the result is computed component-wise.
         */

        if ((!op->arguments[0]->IsIndexed() && op->arguments[0]->GetArraySize() > 0) ||
            (!op->arguments[1]->IsIndexed() && op->arguments[1]->GetArraySize() > 0)) {
            break; // don't accept arrays
        }

        DataType na = op->arguments[0]->GetDatatype();
        DataType nb = op->arguments[1]->GetDatatype();

        if (na == TYPE_INT && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_INT;
        } else if (na == TYPE_IVEC2 && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_IVEC2;
        } else if (na == TYPE_IVEC3 && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_IVEC3;
        } else if (na == TYPE_IVEC4 && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_IVEC4;
        } else if (na == TYPE_IVEC2 && nb == TYPE_IVEC2) {
            valid = true;
            retType = TYPE_IVEC2;
        } else if (na == TYPE_IVEC3 && nb == TYPE_IVEC3) {
            valid = true;
            retType = TYPE_IVEC3;
        } else if (na == TYPE_IVEC4 && nb == TYPE_IVEC4) {
            valid = true;
            retType = TYPE_IVEC4;
            /////
        } else if (na == TYPE_UINT && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UINT;
        } else if (na == TYPE_UVEC2 && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UVEC2;
        } else if (na == TYPE_UVEC3 && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UVEC3;
        } else if (na == TYPE_UVEC4 && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UVEC4;
        } else if (na == TYPE_UVEC2 && nb == TYPE_UVEC2) {
            valid = true;
            retType = TYPE_UVEC2;
        } else if (na == TYPE_UVEC3 && nb == TYPE_UVEC3) {
            valid = true;
            retType = TYPE_UVEC3;
        } else if (na == TYPE_UVEC4 && nb == TYPE_UVEC4) {
            valid = true;
            retType = TYPE_UVEC4;
        }
    } break;
    case OP_ASSIGN_SHIFT_LEFT:
    case OP_ASSIGN_SHIFT_RIGHT:
    case OP_SHIFT_LEFT:
    case OP_SHIFT_RIGHT: {
        if ((!op->arguments[0]->IsIndexed() && op->arguments[0]->GetArraySize() > 0) ||
            (!op->arguments[1]->IsIndexed() && op->arguments[1]->GetArraySize() > 0)) {
            break; // don't accept arrays
        }

        DataType na = op->arguments[0]->GetDatatype();
        DataType nb = op->arguments[1]->GetDatatype();

        if (na == TYPE_INT && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_INT;
        } else if (na == TYPE_IVEC2 && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_IVEC2;
        } else if (na == TYPE_IVEC3 && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_IVEC3;
        } else if (na == TYPE_IVEC4 && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_IVEC4;
        } else if (na == TYPE_IVEC2 && nb == TYPE_IVEC2) {
            valid = true;
            retType = TYPE_IVEC2;
        } else if (na == TYPE_IVEC3 && nb == TYPE_IVEC3) {
            valid = true;
            retType = TYPE_IVEC3;
        } else if (na == TYPE_IVEC4 && nb == TYPE_IVEC4) {
            valid = true;
            retType = TYPE_IVEC4;
        } else if (na == TYPE_UINT && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UINT;
        } else if (na == TYPE_UVEC2 && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UVEC2;
        } else if (na == TYPE_UVEC3 && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UVEC3;
        } else if (na == TYPE_UVEC4 && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UVEC4;
        } else if (na == TYPE_UVEC2 && nb == TYPE_UVEC2) {
            valid = true;
            retType = TYPE_UVEC2;
        } else if (na == TYPE_UVEC3 && nb == TYPE_UVEC3) {
            valid = true;
            retType = TYPE_UVEC3;
        } else if (na == TYPE_UVEC4 && nb == TYPE_UVEC4) {
            valid = true;
            retType = TYPE_UVEC4;
        }
    } break;
    case OP_ASSIGN: {
        int sa = 0;
        int sb = 0;
        if (!op->arguments[0]->IsIndexed()) {
            sa = op->arguments[0]->GetArraySize();
        }
        if (!op->arguments[1]->IsIndexed()) {
            sb = op->arguments[1]->GetArraySize();
        }
        if (sa != sb) {
            break; // don't accept arrays if their sizes are not equal
        }

        DataType na = op->arguments[0]->GetDatatype();
        DataType nb = op->arguments[1]->GetDatatype();
        if (na == TYPE_STRUCT || nb == TYPE_STRUCT) {
            valid = op->arguments[0]->GetDatatypeName() == op->arguments[1]->GetDatatypeName();
        } else {
            valid = na == nb;
        }
        retType = na;
        retSize = sa;
    } break;
    case OP_ASSIGN_ADD:
    case OP_ASSIGN_SUB:
    case OP_ASSIGN_MUL:
    case OP_ASSIGN_DIV: {
        int sa = 0;
        int sb = 0;
        if (!op->arguments[0]->IsIndexed()) {
            sa = op->arguments[0]->GetArraySize();
        }
        if (!op->arguments[1]->IsIndexed()) {
            sb = op->arguments[1]->GetArraySize();
        }
        if (sa > 0 || sb > 0) {
            break; // don't accept arrays
        }

        DataType na = op->arguments[0]->GetDatatype();
        DataType nb = op->arguments[1]->GetDatatype();

        if (na == nb) {
            valid = (na > TYPE_BVEC4 && na <= TYPE_MAT4);
            retType = na;
        } else if (na == TYPE_IVEC2 && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_IVEC2;
        } else if (na == TYPE_IVEC3 && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_IVEC3;
        } else if (na == TYPE_IVEC4 && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_IVEC4;
        } else if (na == TYPE_UVEC2 && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UVEC2;
        } else if (na == TYPE_UVEC3 && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UVEC3;
        } else if (na == TYPE_UVEC4 && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UVEC4;
        } else if (na == TYPE_VEC2 && nb == TYPE_FLOAT) {
            valid = true;
            retType = TYPE_VEC2;
        } else if (na == TYPE_VEC3 && nb == TYPE_FLOAT) {
            valid = true;
            retType = TYPE_VEC3;
        } else if (na == TYPE_VEC4 && nb == TYPE_FLOAT) {
            valid = true;
            retType = TYPE_VEC4;
        } else if (na == TYPE_MAT2 && nb == TYPE_FLOAT) {
            valid = true;
            retType = TYPE_MAT2;
        } else if (na == TYPE_MAT3 && nb == TYPE_FLOAT) {
            valid = true;
            retType = TYPE_MAT3;
        } else if (na == TYPE_MAT4 && nb == TYPE_FLOAT) {
            valid = true;
            retType = TYPE_MAT4;
        } else if (op->op == OP_ASSIGN_MUL && na == TYPE_VEC2 && nb == TYPE_MAT2) {
            valid = true;
            retType = TYPE_VEC2;
        } else if (op->op == OP_ASSIGN_MUL && na == TYPE_VEC3 && nb == TYPE_MAT3) {
            valid = true;
            retType = TYPE_VEC3;
        } else if (op->op == OP_ASSIGN_MUL && na == TYPE_VEC4 && nb == TYPE_MAT4) {
            valid = true;
            retType = TYPE_VEC4;
        }
    } break;
    case OP_ASSIGN_BIT_AND:
    case OP_ASSIGN_BIT_OR:
    case OP_ASSIGN_BIT_XOR:
    case OP_BIT_AND:
    case OP_BIT_OR:
    case OP_BIT_XOR: {
        /*
         * The bitwise operators and (&), exclusive-or (^), and inclusive-or (|). The operands must
         * be of type signed or unsigned integers or integer vectors. The operands cannot be vectors
         * of differing size. If one operand is a scalar and the other a vector, the scalar is
         * applied component-wise to the vector, resulting in the same type as the vector. The
         * fundamental types of the operands (signed or unsigned) must match.
         */

        int sa = 0;
        int sb = 0;
        if (!op->arguments[0]->IsIndexed()) {
            sa = op->arguments[0]->GetArraySize();
        }
        if (!op->arguments[1]->IsIndexed()) {
            sb = op->arguments[1]->GetArraySize();
        }
        if (sa > 0 || sb > 0) {
            break; // don't accept arrays
        }

        DataType na = op->arguments[0]->GetDatatype();
        DataType nb = op->arguments[1]->GetDatatype();

        if (na > nb && op->op >= OP_BIT_AND) {
            // can swap for non assign
            std::swap(na, nb);
        }

        if (na == TYPE_INT && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_INT;
        } else if (na == TYPE_IVEC2 && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_IVEC2;
        } else if (na == TYPE_IVEC3 && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_IVEC3;
        } else if (na == TYPE_IVEC4 && nb == TYPE_INT) {
            valid = true;
            retType = TYPE_IVEC4;
        } else if (na == TYPE_IVEC2 && nb == TYPE_IVEC2) {
            valid = true;
            retType = TYPE_IVEC2;
        } else if (na == TYPE_IVEC3 && nb == TYPE_IVEC3) {
            valid = true;
            retType = TYPE_IVEC3;
        } else if (na == TYPE_IVEC4 && nb == TYPE_IVEC4) {
            valid = true;
            retType = TYPE_IVEC4;
            /////
        } else if (na == TYPE_UINT && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UINT;
        } else if (na == TYPE_UVEC2 && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UVEC2;
        } else if (na == TYPE_UVEC3 && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UVEC3;
        } else if (na == TYPE_UVEC4 && nb == TYPE_UINT) {
            valid = true;
            retType = TYPE_UVEC4;
        } else if (na == TYPE_UVEC2 && nb == TYPE_UVEC2) {
            valid = true;
            retType = TYPE_UVEC2;
        } else if (na == TYPE_UVEC3 && nb == TYPE_UVEC3) {
            valid = true;
            retType = TYPE_UVEC3;
        } else if (na == TYPE_UVEC4 && nb == TYPE_UVEC4) {
            valid = true;
            retType = TYPE_UVEC4;
        }
    } break;
    case OP_BIT_INVERT: { // unaries
        if (!op->arguments[0]->IsIndexed() && op->arguments[0]->GetArraySize() > 0) {
            break; // don't accept arrays
        }

        DataType na = op->arguments[0]->GetDatatype();
        valid = na >= TYPE_INT && na < TYPE_FLOAT;
        retType = na;
    } break;
    case OP_SELECT_IF: {
        int sa = 0;
        int sb = 0;
        if (!op->arguments[1]->IsIndexed()) {
            sa = op->arguments[1]->GetArraySize();
        }
        if (!op->arguments[2]->IsIndexed()) {
            sb = op->arguments[2]->GetArraySize();
        }
        if (sa != sb) {
            break; // don't accept arrays if their sizes are not equal
        }

        DataType na = op->arguments[0]->GetDatatype();
        DataType nb = op->arguments[1]->GetDatatype();
        DataType nc = op->arguments[2]->GetDatatype();

        bool isSame = false;
        if (nb == nc) {
            isSame = true;

            if (nb == TYPE_STRUCT) {
                std::string tb = op->arguments[1]->GetDatatypeName();
                std::string tc = op->arguments[2]->GetDatatypeName();

                if (tb != tc) {
                    break;
                }

                retStructName = tb;
            }
        }

        valid = na == TYPE_BOOL && isSame && !IsSamplerType(nb);
        retType = nb;
        retSize = sa;
    } break;
    default: {
        RUNIC_SHADER_FAIL_V(false);
    }
    }

    if (outRetType) {
        *outRetType = retType;
    }
    if (outRetSize) {
        *outRetSize = retSize;
    }
    if (outRetStructName) {
        *outRetStructName = retStructName;
    }

    if (valid) {
        if (op->arguments[0]->GetDatatype() == TYPE_STRUCT) {
            return true; // Only applies on ==/!= operators for structs.
        }

        if (!block || block->useOpEval) {
            // Need to be placed here and not in the `_reduce_expression` because otherwise expressions
            // like `1 + 2 / 2` will not work correctly.
            valid = EvalOperator(block, functionInfo, op);
        }
    }

    return valid;
}

std::vector<ShaderLanguage::Scalar> ShaderLanguage::GetNodeValues(const BlockNode *block,
                                                                  const FunctionInfo &functionInfo,
                                                                  Node *node) {
    std::vector<Scalar> result;

    switch (node->type) {
    case Node::NODE_TYPE_VARIABLE: {
        FindIdentifier(block, false, functionInfo, static_cast<VariableNode *>(node)->name, nullptr,
                       nullptr, nullptr, nullptr, nullptr, &result);
    } break;
    default: {
        result = node->GetValues();
    } break;
    }

    return result;
}

bool ShaderLanguage::EvalOperator(const BlockNode *block, const FunctionInfo &functionInfo,
                                  OperatorNode *op) {
    bool isValid = true;

    switch (op->op) {
    case OP_EQUAL:
    case OP_NOT_EQUAL:
    case OP_LESS:
    case OP_LESS_EQUAL:
    case OP_GREATER:
    case OP_GREATER_EQUAL:
    case OP_AND:
    case OP_OR:
    case OP_ADD:
    case OP_SUB:
    case OP_MUL:
    case OP_DIV:
    case OP_MOD:
    case OP_SHIFT_LEFT:
    case OP_SHIFT_RIGHT:
    case OP_BIT_AND:
    case OP_BIT_OR:
    case OP_BIT_XOR: {
        DataType a = op->arguments[0]->GetDatatype();
        DataType b = op->arguments[1]->GetDatatype();

        bool isOpVecTransform = false;
        if (op->op == OP_MUL) {
            DataType ta = a;
            DataType tb = b;

            if (ta > tb) {
                std::swap(ta, tb);
            }
            if (ta == TYPE_VEC2 && tb == TYPE_MAT2) {
                isOpVecTransform = true;
            } else if (ta == TYPE_VEC3 && tb == TYPE_MAT3) {
                isOpVecTransform = true;
            } else if (ta == TYPE_VEC4 && tb == TYPE_MAT4) {
                isOpVecTransform = true;
            }
        }

        std::vector<Scalar> va = GetNodeValues(block, functionInfo, op->arguments[0]);
        std::vector<Scalar> vb = GetNodeValues(block, functionInfo, op->arguments[1]);

        if (isOpVecTransform) {
            op->values = EvalVectorTransform(va, vb, a, b, op->GetDatatype());
        } else {
            op->values = EvalVector(va, vb, a, b, op->GetDatatype(), op->op, isValid);
        }
    } break;
    case OP_NOT:
    case OP_NEGATE:
    case OP_BIT_INVERT: {
        op->values = EvalUnaryVector(GetNodeValues(block, functionInfo, op->arguments[0]),
                                     op->GetDatatype(), op->op);
    } break;
    default: {
    } break;
    }

    return isValid;
}

ShaderLanguage::Scalar ShaderLanguage::EvalUnaryScalar(const Scalar &a, Operator op,
                                                       DataType retType) {
    Scalar scalar;

    switch (op) {
    case OP_NOT: {
        scalar.boolean = !a.boolean;
    } break;
    case OP_NEGATE: {
        if (retType >= TYPE_INT && retType <= TYPE_IVEC4) {
            scalar.sint = -a.sint;
        } else if (retType >= TYPE_UINT && retType <= TYPE_UVEC4) {
            // Intentionally wrap the unsigned int value, because GLSL does.
            scalar.uint = 0 - a.uint;
        } else { // float types
            scalar.real = -scalar.real;
        }
    } break;
    case OP_BIT_INVERT: {
        if (retType >= TYPE_INT && retType <= TYPE_IVEC4) {
            scalar.sint = ~a.sint;
        } else { // uint types
            scalar.uint = ~a.uint;
        }
    } break;
    default: {
    } break;
    }

    return scalar;
}

ShaderLanguage::Scalar ShaderLanguage::EvalScalar(const Scalar &a, const Scalar &b, Operator op,
                                                  DataType retType, bool &outIsValid) {
    Scalar scalar;

    switch (op) {
    case OP_EQUAL: {
        scalar.boolean = a.boolean == b.boolean;
    } break;
    case OP_NOT_EQUAL: {
        scalar.boolean = a.boolean != b.boolean;
    } break;
    case OP_LESS: {
        if (retType == TYPE_INT) {
            scalar.boolean = a.sint < b.sint;
        } else if (retType == TYPE_UINT) {
            scalar.boolean = a.uint < b.uint;
        } else { // float type
            scalar.boolean = a.real < b.real;
        }
    } break;
    case OP_LESS_EQUAL: {
        if (retType == TYPE_INT) {
            scalar.boolean = a.sint <= b.sint;
        } else if (retType == TYPE_UINT) {
            scalar.boolean = a.uint <= b.uint;
        } else { // float type
            scalar.boolean = a.real <= b.real;
        }
    } break;
    case OP_GREATER: {
        if (retType == TYPE_INT) {
            scalar.boolean = a.sint > b.sint;
        } else if (retType == TYPE_UINT) {
            scalar.boolean = a.uint > b.uint;
        } else { // float type
            scalar.boolean = a.real > b.real;
        }
    } break;
    case OP_GREATER_EQUAL: {
        if (retType == TYPE_INT) {
            scalar.boolean = a.sint >= b.sint;
        } else if (retType == TYPE_UINT) {
            scalar.boolean = a.uint >= b.uint;
        } else { // float type
            scalar.boolean = a.real >= b.real;
        }
    } break;
    case OP_AND: {
        scalar.boolean = a.boolean && b.boolean;
    } break;
    case OP_OR: {
        scalar.boolean = a.boolean || b.boolean;
    } break;
    case OP_ADD: {
        if (retType >= TYPE_INT && retType <= TYPE_IVEC4) {
            scalar.sint = a.sint + b.sint;
        } else if (retType >= TYPE_UINT && retType <= TYPE_UVEC4) {
            scalar.uint = a.uint + b.uint;
        } else { // float + matrix types
            scalar.real = a.real + b.real;
        }
    } break;
    case OP_SUB: {
        if (retType >= TYPE_INT && retType <= TYPE_IVEC4) {
            scalar.sint = a.sint - b.sint;
        } else if (retType >= TYPE_UINT && retType <= TYPE_UVEC4) {
            scalar.uint = a.uint - b.uint;
        } else { // float + matrix types
            scalar.real = a.real - b.real;
        }
    } break;
    case OP_MUL: {
        if (retType >= TYPE_INT && retType <= TYPE_IVEC4) {
            scalar.sint = a.sint * b.sint;
        } else if (retType >= TYPE_UINT && retType <= TYPE_UVEC4) {
            scalar.uint = a.uint * b.uint;
        } else { // float + matrix types
            scalar.real = a.real * b.real;
        }
    } break;
    case OP_DIV: {
        if (retType >= TYPE_INT && retType <= TYPE_IVEC4) {
            if (b.sint == 0) {
                SetError("Division by zero error.");
                outIsValid = false;
                break;
            }
            scalar.sint = a.sint / b.sint;
        } else if (retType == TYPE_UINT && retType <= TYPE_UVEC4) {
            if (b.uint == 0U) {
                SetError("Division by zero error.");
                outIsValid = false;
                break;
            }
            scalar.uint = a.uint / b.uint;
        } else { // float + matrix types
            scalar.real = a.real / b.real;
        }
    } break;
    case OP_MOD: {
        if (retType >= TYPE_INT && retType <= TYPE_IVEC4) {
            if (b.sint == 0) {
                SetError("Modulo by zero error.");
                outIsValid = false;
                break;
            }
            scalar.sint = a.sint % b.sint;
        } else { // uint types
            if (b.uint == 0U) {
                SetError("Modulo by zero error.");
                outIsValid = false;
                break;
            }
            scalar.uint = a.uint % b.uint;
        }
    } break;
    case OP_SHIFT_LEFT: {
        if (retType >= TYPE_INT && retType <= TYPE_IVEC4) {
            scalar.sint = a.sint << b.sint;
        } else { // uint types
            scalar.uint = a.uint << b.uint;
        }
    } break;
    case OP_SHIFT_RIGHT: {
        if (retType >= TYPE_INT && retType <= TYPE_IVEC4) {
            scalar.sint = a.sint >> b.sint;
        } else { // uint types
            scalar.uint = a.uint >> b.uint;
        }
    } break;
    case OP_BIT_AND: {
        if (retType >= TYPE_INT && retType <= TYPE_IVEC4) {
            scalar.sint = a.sint & b.sint;
        } else { // uint types
            scalar.uint = a.uint & b.uint;
        }
    } break;
    case OP_BIT_OR: {
        if (retType >= TYPE_INT && retType <= TYPE_IVEC4) {
            scalar.sint = a.sint | b.sint;
        } else { // uint types
            scalar.uint = a.uint | b.uint;
        }
    } break;
    case OP_BIT_XOR: {
        if (retType >= TYPE_INT && retType <= TYPE_IVEC4) {
            scalar.sint = a.sint ^ b.sint;
        } else { // uint types
            scalar.uint = a.uint ^ b.uint;
        }
    } break;
    default: {
    } break;
    }

    return scalar;
}

std::vector<ShaderLanguage::Scalar> ShaderLanguage::EvalUnaryVector(const std::vector<Scalar> &va,
                                                                    DataType retType, Operator op) {
    std::uint32_t size = GetDatatypeComponentCount(retType);
    if (std::ssize(va) != retType) {
        return std::vector<Scalar>(); // Non-evaluable values should not be parsed further.
    }
    std::vector<Scalar> value;
    value.resize(size);

    Scalar *w = value.data();
    for (std::uint32_t i = 0U; i < size; i++) {
        w[i] = EvalUnaryScalar(va[i], op, retType);
    }
    return value;
}

std::vector<ShaderLanguage::Scalar> ShaderLanguage::EvalVector(const std::vector<Scalar> &va,
                                                               const std::vector<Scalar> &vb,
                                                               DataType leftType,
                                                               DataType rightType, DataType retType,
                                                               Operator op, bool &outIsValid) {
    std::uint32_t leftSize = GetDatatypeComponentCount(leftType);
    std::uint32_t rightSize = GetDatatypeComponentCount(rightType);

    if (std::ssize(va) != leftSize || std::ssize(vb) != rightSize) {
        return std::vector<Scalar>(); // Non-evaluable values should not be parsed further.
    }

    std::uint32_t retSize = GetDatatypeComponentCount(retType);
    std::vector<Scalar> value;
    value.resize(retSize);

    Scalar *w = value.data();
    for (std::uint32_t i = 0U; i < retSize; i++) {
        w[i] = EvalScalar(va[std::min(i, leftSize - 1)], vb[std::min(i, rightSize - 1)], op, retType,
                          outIsValid);
        if (!outIsValid) {
            return value;
        }
    }
    return value;
}

std::vector<ShaderLanguage::Scalar>
ShaderLanguage::EvalVectorTransform(const std::vector<Scalar> &va, const std::vector<Scalar> &vb,
                                    DataType leftType, DataType rightType, DataType retType) {
    std::uint32_t leftSize = GetDatatypeComponentCount(leftType);
    std::uint32_t rightSize = GetDatatypeComponentCount(rightType);

    if (std::ssize(va) != leftSize || std::ssize(vb) != rightSize) {
        return std::vector<Scalar>(); // Non-evaluable values should not be parsed further.
    }

    std::uint32_t retSize = GetDatatypeComponentCount(retType);
    std::vector<Scalar> value;
    value.resize(retSize);

    Scalar *w = value.data();
    switch (retType) {
    case TYPE_VEC2: {
        if (leftSize == 2) { // v * m
            const FoldVector v{va[0].real, va[1].real};

            w[0].real = (vb[0].real * v.x + vb[1].real * v.y);
            w[1].real = (vb[2].real * v.x + vb[3].real * v.y);
        } else { // m * v
            const FoldVector v{vb[0].real, vb[1].real};

            w[0].real = (va[0].real * v.x + va[2].real * v.y);
            w[1].real = (va[1].real * v.x + va[3].real * v.y);
        }
    } break;
    case TYPE_VEC3: {
        if (leftSize == 3) { // v * m
            const FoldVector v{va[0].real, va[1].real, va[2].real};

            w[0].real = (vb[0].real * v.x + vb[1].real * v.y + vb[2].real * v.z);
            w[1].real = (vb[3].real * v.x + vb[4].real * v.y + vb[5].real * v.z);
            w[2].real = (vb[6].real * v.x + vb[7].real * v.y + vb[8].real * v.z);
        } else { // m * v
            const FoldVector v{vb[0].real, vb[1].real, vb[2].real};

            w[0].real = (va[0].real * v.x + va[3].real * v.y + va[6].real * v.z);
            w[1].real = (va[1].real * v.x + va[4].real * v.y + va[7].real * v.z);
            w[2].real = (va[2].real * v.x + va[5].real * v.y + va[8].real * v.z);
        }
    } break;
    case TYPE_VEC4: {
        if (leftSize == 4) { // v * m
            const FoldVector v{va[0].real, va[1].real, va[2].real, va[3].real};

            w[0].real = (vb[0].real * v.x + vb[1].real * v.y + vb[2].real * v.z + vb[3].real * v.w);
            w[1].real = (vb[4].real * v.x + vb[5].real * v.y + vb[6].real * v.z + vb[7].real * v.w);
            w[2].real =
                (vb[8].real * v.x + vb[9].real * v.y + vb[10].real * v.z + vb[11].real * v.w);
            w[3].real =
                (vb[12].real * v.x + vb[13].real * v.y + vb[14].real * v.z + vb[15].real * v.w);
        } else { // m * v
            // The matrix is va, as for vec2 and vec3 (Godot 4.7.2 read vb here; 4.8 fixed it the same way).
            const FoldVector v{vb[0].real, vb[1].real, vb[2].real, vb[3].real};

            w[0].real =
                (va[0].real * v.x + va[4].real * v.y + va[8].real * v.z + va[12].real * v.w);
            w[1].real =
                (va[1].real * v.x + va[5].real * v.y + va[9].real * v.z + va[13].real * v.w);
            w[2].real =
                (va[2].real * v.x + va[6].real * v.y + va[10].real * v.z + va[14].real * v.w);
            w[3].real =
                (va[3].real * v.x + va[7].real * v.y + va[11].real * v.z + va[15].real * v.w);
        }
    } break;
    default: {
    } break;
    }

    return value;
}

const ShaderLanguage::BuiltinFuncDef ShaderLanguage::m_BuiltinFuncDefs[] = {
    // Constructors.

    {"bvec2", TYPE_BVEC2, {TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec2", TYPE_BVEC2, {TYPE_BOOL, TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec3", TYPE_BVEC3, {TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec3", TYPE_BVEC3, {TYPE_BOOL, TYPE_BOOL, TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec3", TYPE_BVEC3, {TYPE_BVEC2, TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec3", TYPE_BVEC3, {TYPE_BOOL, TYPE_BVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec4", TYPE_BVEC4, {TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec4",
     TYPE_BVEC4,
     {TYPE_BOOL, TYPE_BOOL, TYPE_BOOL, TYPE_BOOL, TYPE_VOID},
     {""},
     TAG_GLOBAL,
     false},
    {"bvec4", TYPE_BVEC4, {TYPE_BOOL, TYPE_BVEC2, TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec4", TYPE_BVEC4, {TYPE_BVEC2, TYPE_BOOL, TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec4", TYPE_BVEC4, {TYPE_BOOL, TYPE_BOOL, TYPE_BVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec4", TYPE_BVEC4, {TYPE_BOOL, TYPE_BVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec4", TYPE_BVEC4, {TYPE_BVEC3, TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec4", TYPE_BVEC4, {TYPE_BVEC2, TYPE_BVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"vec2", TYPE_VEC2, {TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec2", TYPE_VEC2, {TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec3", TYPE_VEC3, {TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec3", TYPE_VEC3, {TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec3", TYPE_VEC3, {TYPE_VEC2, TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec3", TYPE_VEC3, {TYPE_FLOAT, TYPE_VEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec4", TYPE_VEC4, {TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec4",
     TYPE_VEC4,
     {TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID},
     {""},
     TAG_GLOBAL,
     false},
    {"vec4", TYPE_VEC4, {TYPE_FLOAT, TYPE_VEC2, TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec4", TYPE_VEC4, {TYPE_VEC2, TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec4", TYPE_VEC4, {TYPE_FLOAT, TYPE_FLOAT, TYPE_VEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec4", TYPE_VEC4, {TYPE_FLOAT, TYPE_VEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec4", TYPE_VEC4, {TYPE_VEC3, TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec4", TYPE_VEC4, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"ivec2", TYPE_IVEC2, {TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec2", TYPE_IVEC2, {TYPE_INT, TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec3", TYPE_IVEC3, {TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec3", TYPE_IVEC3, {TYPE_INT, TYPE_INT, TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec3", TYPE_IVEC3, {TYPE_IVEC2, TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec3", TYPE_IVEC3, {TYPE_INT, TYPE_IVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec4", TYPE_IVEC4, {TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec4",
     TYPE_IVEC4,
     {TYPE_INT, TYPE_INT, TYPE_INT, TYPE_INT, TYPE_VOID},
     {""},
     TAG_GLOBAL,
     false},
    {"ivec4", TYPE_IVEC4, {TYPE_INT, TYPE_IVEC2, TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec4", TYPE_IVEC4, {TYPE_IVEC2, TYPE_INT, TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec4", TYPE_IVEC4, {TYPE_INT, TYPE_INT, TYPE_IVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec4", TYPE_IVEC4, {TYPE_INT, TYPE_IVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec4", TYPE_IVEC4, {TYPE_IVEC3, TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec4", TYPE_IVEC4, {TYPE_IVEC2, TYPE_IVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"uvec2", TYPE_UVEC2, {TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec2", TYPE_UVEC2, {TYPE_UINT, TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec3", TYPE_UVEC3, {TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec3", TYPE_UVEC3, {TYPE_UINT, TYPE_UINT, TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec3", TYPE_UVEC3, {TYPE_UVEC2, TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec3", TYPE_UVEC3, {TYPE_UINT, TYPE_UVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec4", TYPE_UVEC4, {TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec4",
     TYPE_UVEC4,
     {TYPE_UINT, TYPE_UINT, TYPE_UINT, TYPE_UINT, TYPE_VOID},
     {""},
     TAG_GLOBAL,
     false},
    {"uvec4", TYPE_UVEC4, {TYPE_UINT, TYPE_UVEC2, TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec4", TYPE_UVEC4, {TYPE_UVEC2, TYPE_UINT, TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec4", TYPE_UVEC4, {TYPE_UINT, TYPE_UINT, TYPE_UVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec4", TYPE_UVEC4, {TYPE_UINT, TYPE_UVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec4", TYPE_UVEC4, {TYPE_UVEC3, TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec4", TYPE_UVEC4, {TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"mat2", TYPE_MAT2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"mat3", TYPE_MAT3, {TYPE_VEC3, TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"mat4",
     TYPE_MAT4,
     {TYPE_VEC4, TYPE_VEC4, TYPE_VEC4, TYPE_VEC4, TYPE_VOID},
     {""},
     TAG_GLOBAL,
     false},

    {"mat2", TYPE_MAT2, {TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"mat3", TYPE_MAT3, {TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"mat4", TYPE_MAT4, {TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    // Conversion scalars.

    {"int", TYPE_INT, {TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"int", TYPE_INT, {TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"int", TYPE_INT, {TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"int", TYPE_INT, {TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"float", TYPE_FLOAT, {TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"float", TYPE_FLOAT, {TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"float", TYPE_FLOAT, {TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"float", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"uint", TYPE_UINT, {TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uint", TYPE_UINT, {TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uint", TYPE_UINT, {TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uint", TYPE_UINT, {TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"bool", TYPE_BOOL, {TYPE_BOOL, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bool", TYPE_BOOL, {TYPE_INT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bool", TYPE_BOOL, {TYPE_UINT, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bool", TYPE_BOOL, {TYPE_FLOAT, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    // Conversion vectors.

    {"ivec2", TYPE_IVEC2, {TYPE_BVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec2", TYPE_IVEC2, {TYPE_IVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec2", TYPE_IVEC2, {TYPE_UVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec2", TYPE_IVEC2, {TYPE_VEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"vec2", TYPE_VEC2, {TYPE_BVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec2", TYPE_VEC2, {TYPE_IVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec2", TYPE_VEC2, {TYPE_UVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec2", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"uvec2", TYPE_UVEC2, {TYPE_BVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec2", TYPE_UVEC2, {TYPE_IVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec2", TYPE_UVEC2, {TYPE_UVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec2", TYPE_UVEC2, {TYPE_VEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"bvec2", TYPE_BVEC2, {TYPE_BVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec2", TYPE_BVEC2, {TYPE_IVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec2", TYPE_BVEC2, {TYPE_UVEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec2", TYPE_BVEC2, {TYPE_VEC2, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"ivec3", TYPE_IVEC3, {TYPE_BVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec3", TYPE_IVEC3, {TYPE_IVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec3", TYPE_IVEC3, {TYPE_UVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec3", TYPE_IVEC3, {TYPE_VEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"vec3", TYPE_VEC3, {TYPE_BVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec3", TYPE_VEC3, {TYPE_IVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec3", TYPE_VEC3, {TYPE_UVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec3", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"uvec3", TYPE_UVEC3, {TYPE_BVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec3", TYPE_UVEC3, {TYPE_IVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec3", TYPE_UVEC3, {TYPE_UVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec3", TYPE_UVEC3, {TYPE_VEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"bvec3", TYPE_BVEC3, {TYPE_BVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec3", TYPE_BVEC3, {TYPE_IVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec3", TYPE_BVEC3, {TYPE_UVEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec3", TYPE_BVEC3, {TYPE_VEC3, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"ivec4", TYPE_IVEC4, {TYPE_BVEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec4", TYPE_IVEC4, {TYPE_IVEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec4", TYPE_IVEC4, {TYPE_UVEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"ivec4", TYPE_IVEC4, {TYPE_VEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"vec4", TYPE_VEC4, {TYPE_BVEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec4", TYPE_VEC4, {TYPE_IVEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec4", TYPE_VEC4, {TYPE_UVEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"vec4", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"uvec4", TYPE_UVEC4, {TYPE_BVEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec4", TYPE_UVEC4, {TYPE_IVEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec4", TYPE_UVEC4, {TYPE_UVEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"uvec4", TYPE_UVEC4, {TYPE_VEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    {"bvec4", TYPE_BVEC4, {TYPE_BVEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec4", TYPE_BVEC4, {TYPE_IVEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec4", TYPE_BVEC4, {TYPE_UVEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"bvec4", TYPE_BVEC4, {TYPE_VEC4, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    // Conversion between matrixes.

    {"mat2", TYPE_MAT2, {TYPE_MAT3, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"mat2", TYPE_MAT2, {TYPE_MAT4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"mat3", TYPE_MAT3, {TYPE_MAT2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"mat3", TYPE_MAT3, {TYPE_MAT4, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"mat4", TYPE_MAT4, {TYPE_MAT2, TYPE_VOID}, {""}, TAG_GLOBAL, false},
    {"mat4", TYPE_MAT4, {TYPE_MAT3, TYPE_VOID}, {""}, TAG_GLOBAL, false},

    // Built-ins - trigonometric functions.
    // radians

    {"radians", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"degrees"}, TAG_GLOBAL, false},
    {"radians", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"degrees"}, TAG_GLOBAL, false},
    {"radians", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"degrees"}, TAG_GLOBAL, false},
    {"radians", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"degrees"}, TAG_GLOBAL, false},

    // degrees

    {"degrees", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"radians"}, TAG_GLOBAL, false},
    {"degrees", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"radians"}, TAG_GLOBAL, false},
    {"degrees", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"radians"}, TAG_GLOBAL, false},
    {"degrees", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"radians"}, TAG_GLOBAL, false},

    // sin

    {"sin", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"angle"}, TAG_GLOBAL, false},
    {"sin", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"angle"}, TAG_GLOBAL, false},
    {"sin", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"angle"}, TAG_GLOBAL, false},
    {"sin", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"angle"}, TAG_GLOBAL, false},

    // cos

    {"cos", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"angle"}, TAG_GLOBAL, false},
    {"cos", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"angle"}, TAG_GLOBAL, false},
    {"cos", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"angle"}, TAG_GLOBAL, false},
    {"cos", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"angle"}, TAG_GLOBAL, false},

    // tan

    {"tan", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"angle"}, TAG_GLOBAL, false},
    {"tan", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"angle"}, TAG_GLOBAL, false},
    {"tan", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"angle"}, TAG_GLOBAL, false},
    {"tan", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"angle"}, TAG_GLOBAL, false},

    // asin

    {"asin", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"asin", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"asin", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"asin", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // acos

    {"acos", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"acos", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"acos", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"acos", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // atan

    {"atan", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"y_over_x"}, TAG_GLOBAL, false},
    {"atan", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"y_over_x"}, TAG_GLOBAL, false},
    {"atan", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"y_over_x"}, TAG_GLOBAL, false},
    {"atan", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"y_over_x"}, TAG_GLOBAL, false},
    {"atan", TYPE_FLOAT, {TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID}, {"y", "x"}, TAG_GLOBAL, false},
    {"atan", TYPE_VEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"y", "x"}, TAG_GLOBAL, false},
    {"atan", TYPE_VEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"y", "x"}, TAG_GLOBAL, false},
    {"atan", TYPE_VEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"y", "x"}, TAG_GLOBAL, false},

    // sinh

    {"sinh", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"sinh", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"sinh", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"sinh", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // cosh

    {"cosh", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"cosh", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"cosh", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"cosh", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // tanh

    {"tanh", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"tanh", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"tanh", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"tanh", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // asinh

    {"asinh", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"asinh", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"asinh", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"asinh", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // acosh

    {"acosh", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"acosh", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"acosh", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"acosh", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // atanh

    {"atanh", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"atanh", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"atanh", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"atanh", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // Builtins - exponential functions.
    // pow

    {"pow", TYPE_FLOAT, {TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID}, {"x", "y"}, TAG_GLOBAL, false},
    {"pow", TYPE_VEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"x", "y"}, TAG_GLOBAL, false},
    {"pow", TYPE_VEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"x", "y"}, TAG_GLOBAL, false},
    {"pow", TYPE_VEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"x", "y"}, TAG_GLOBAL, false},

    // exp

    {"exp", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"exp", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"exp", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"exp", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // log

    {"log", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"log", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"log", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"log", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // exp2

    {"exp2", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"exp2", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"exp2", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"exp2", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // log2

    {"log2", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"log2", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"log2", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"log2", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // sqrt

    {"sqrt", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"sqrt", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"sqrt", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"sqrt", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // inversesqrt

    {"inversesqrt", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"inversesqrt", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"inversesqrt", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"inversesqrt", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // Built-ins - common functions.
    // abs

    {"abs", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"abs", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"abs", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"abs", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    {"abs", TYPE_INT, {TYPE_INT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"abs", TYPE_IVEC2, {TYPE_IVEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"abs", TYPE_IVEC3, {TYPE_IVEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"abs", TYPE_IVEC4, {TYPE_IVEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // sign

    {"sign", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"sign", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"sign", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"sign", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    {"sign", TYPE_INT, {TYPE_INT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"sign", TYPE_IVEC2, {TYPE_IVEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"sign", TYPE_IVEC3, {TYPE_IVEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"sign", TYPE_IVEC4, {TYPE_IVEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // floor

    {"floor", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"floor", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"floor", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"floor", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // trunc

    {"trunc", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"trunc", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"trunc", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"trunc", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // round

    {"round", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"round", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"round", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"round", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // roundEven

    {"roundEven", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"roundEven", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"roundEven", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"roundEven", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // ceil

    {"ceil", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"ceil", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"ceil", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"ceil", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // fract

    {"fract", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"fract", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"fract", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"fract", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // mod

    {"mod", TYPE_FLOAT, {TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID}, {"x", "y"}, TAG_GLOBAL, false},
    {"mod", TYPE_VEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"x", "y"}, TAG_GLOBAL, false},
    {"mod", TYPE_VEC2, {TYPE_VEC2, TYPE_FLOAT, TYPE_VOID}, {"x", "y"}, TAG_GLOBAL, false},
    {"mod", TYPE_VEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"x", "y"}, TAG_GLOBAL, false},
    {"mod", TYPE_VEC3, {TYPE_VEC3, TYPE_FLOAT, TYPE_VOID}, {"x", "y"}, TAG_GLOBAL, false},
    {"mod", TYPE_VEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"x", "y"}, TAG_GLOBAL, false},
    {"mod", TYPE_VEC4, {TYPE_VEC4, TYPE_FLOAT, TYPE_VOID}, {"x", "y"}, TAG_GLOBAL, false},

    // modf

    {"modf", TYPE_FLOAT, {TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID}, {"x", "i"}, TAG_GLOBAL, false},
    {"modf", TYPE_VEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"x", "i"}, TAG_GLOBAL, false},
    {"modf", TYPE_VEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"x", "i"}, TAG_GLOBAL, false},
    {"modf", TYPE_VEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"x", "i"}, TAG_GLOBAL, false},

    // min

    {"min", TYPE_FLOAT, {TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_VEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_VEC2, {TYPE_VEC2, TYPE_FLOAT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_VEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_VEC3, {TYPE_VEC3, TYPE_FLOAT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_VEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_VEC4, {TYPE_VEC4, TYPE_FLOAT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"min", TYPE_INT, {TYPE_INT, TYPE_INT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_IVEC2, {TYPE_IVEC2, TYPE_IVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_IVEC2, {TYPE_IVEC2, TYPE_INT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_IVEC3, {TYPE_IVEC3, TYPE_IVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_IVEC3, {TYPE_IVEC3, TYPE_INT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_IVEC4, {TYPE_IVEC4, TYPE_IVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_IVEC4, {TYPE_IVEC4, TYPE_INT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"min", TYPE_UINT, {TYPE_UINT, TYPE_UINT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_UVEC2, {TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_UVEC2, {TYPE_UVEC2, TYPE_UINT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_UVEC3, {TYPE_UVEC3, TYPE_UVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_UVEC3, {TYPE_UVEC3, TYPE_UINT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_UVEC4, {TYPE_UVEC4, TYPE_UVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"min", TYPE_UVEC4, {TYPE_UVEC4, TYPE_UINT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    // max

    {"max", TYPE_FLOAT, {TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_VEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_VEC2, {TYPE_VEC2, TYPE_FLOAT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_VEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_VEC3, {TYPE_VEC3, TYPE_FLOAT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_VEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_VEC4, {TYPE_VEC4, TYPE_FLOAT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"max", TYPE_INT, {TYPE_INT, TYPE_INT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_IVEC2, {TYPE_IVEC2, TYPE_IVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_IVEC2, {TYPE_IVEC2, TYPE_INT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_IVEC3, {TYPE_IVEC3, TYPE_IVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_IVEC3, {TYPE_IVEC3, TYPE_INT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_IVEC4, {TYPE_IVEC4, TYPE_IVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_IVEC4, {TYPE_IVEC4, TYPE_INT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"max", TYPE_UINT, {TYPE_UINT, TYPE_UINT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_UVEC2, {TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_UVEC2, {TYPE_UVEC2, TYPE_UINT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_UVEC3, {TYPE_UVEC3, TYPE_UVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_UVEC3, {TYPE_UVEC3, TYPE_UINT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_UVEC4, {TYPE_UVEC4, TYPE_UVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"max", TYPE_UVEC4, {TYPE_UVEC4, TYPE_UINT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    // clamp

    {"clamp",
     TYPE_FLOAT,
     {TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_VEC2,
     {TYPE_VEC2, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_VEC3,
     {TYPE_VEC3, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_VEC4,
     {TYPE_VEC4, TYPE_VEC4, TYPE_VEC4, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_VEC2,
     {TYPE_VEC2, TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_VEC3,
     {TYPE_VEC3, TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_VEC4,
     {TYPE_VEC4, TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},

    {"clamp",
     TYPE_INT,
     {TYPE_INT, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_IVEC2,
     {TYPE_IVEC2, TYPE_IVEC2, TYPE_IVEC2, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_IVEC3,
     {TYPE_IVEC3, TYPE_IVEC3, TYPE_IVEC3, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_IVEC4,
     {TYPE_IVEC4, TYPE_IVEC4, TYPE_IVEC4, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_IVEC2,
     {TYPE_IVEC2, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_IVEC3,
     {TYPE_IVEC3, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_IVEC4,
     {TYPE_IVEC4, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},

    {"clamp",
     TYPE_UINT,
     {TYPE_UINT, TYPE_UINT, TYPE_UINT, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_UVEC2,
     {TYPE_UVEC2, TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_UVEC3,
     {TYPE_UVEC3, TYPE_UVEC3, TYPE_UVEC3, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_UVEC4,
     {TYPE_UVEC4, TYPE_UVEC4, TYPE_UVEC4, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_UVEC2,
     {TYPE_UVEC2, TYPE_UINT, TYPE_UINT, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_UVEC3,
     {TYPE_UVEC3, TYPE_UINT, TYPE_UINT, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},
    {"clamp",
     TYPE_UVEC4,
     {TYPE_UVEC4, TYPE_UINT, TYPE_UINT, TYPE_VOID},
     {"x", "minVal", "maxVal"},
     TAG_GLOBAL,
     false},

    // mix

    {"mix",
     TYPE_FLOAT,
     {TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID},
     {"a", "b", "value"},
     TAG_GLOBAL,
     false},
    {"mix",
     TYPE_VEC2,
     {TYPE_VEC2, TYPE_VEC2, TYPE_FLOAT, TYPE_VOID},
     {"a", "b", "value"},
     TAG_GLOBAL,
     false},
    {"mix",
     TYPE_VEC2,
     {TYPE_VEC2, TYPE_VEC2, TYPE_BVEC2, TYPE_VOID},
     {"a", "b", "value"},
     TAG_GLOBAL,
     false},
    {"mix",
     TYPE_VEC2,
     {TYPE_VEC2, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"a", "b", "value"},
     TAG_GLOBAL,
     false},
    {"mix",
     TYPE_VEC3,
     {TYPE_VEC3, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"a", "b", "value"},
     TAG_GLOBAL,
     false},
    {"mix",
     TYPE_VEC3,
     {TYPE_VEC3, TYPE_VEC3, TYPE_BVEC3, TYPE_VOID},
     {"a", "b", "value"},
     TAG_GLOBAL,
     false},
    {"mix",
     TYPE_VEC3,
     {TYPE_VEC3, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"a", "b", "value"},
     TAG_GLOBAL,
     false},
    {"mix",
     TYPE_VEC4,
     {TYPE_VEC4, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"a", "b", "value"},
     TAG_GLOBAL,
     false},
    {"mix",
     TYPE_VEC4,
     {TYPE_VEC4, TYPE_VEC4, TYPE_BVEC4, TYPE_VOID},
     {"a", "b", "value"},
     TAG_GLOBAL,
     false},
    {"mix",
     TYPE_VEC4,
     {TYPE_VEC4, TYPE_VEC4, TYPE_VEC4, TYPE_VOID},
     {"a", "b", "value"},
     TAG_GLOBAL,
     false},

    // step

    {"step", TYPE_FLOAT, {TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID}, {"edge", "x"}, TAG_GLOBAL, false},
    {"step", TYPE_VEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"edge", "x"}, TAG_GLOBAL, false},
    {"step", TYPE_VEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"edge", "x"}, TAG_GLOBAL, false},
    {"step", TYPE_VEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"edge", "x"}, TAG_GLOBAL, false},
    {"step", TYPE_VEC2, {TYPE_FLOAT, TYPE_VEC2, TYPE_VOID}, {"edge", "x"}, TAG_GLOBAL, false},
    {"step", TYPE_VEC3, {TYPE_FLOAT, TYPE_VEC3, TYPE_VOID}, {"edge", "x"}, TAG_GLOBAL, false},
    {"step", TYPE_VEC4, {TYPE_FLOAT, TYPE_VEC4, TYPE_VOID}, {"edge", "x"}, TAG_GLOBAL, false},

    // smoothstep

    {"smoothstep",
     TYPE_FLOAT,
     {TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID},
     {"edge0", "edge1", "value"},
     TAG_GLOBAL,
     false},
    {"smoothstep",
     TYPE_VEC2,
     {TYPE_VEC2, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"edge0", "edge1", "value"},
     TAG_GLOBAL,
     false},
    {"smoothstep",
     TYPE_VEC3,
     {TYPE_VEC3, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"edge0", "edge1", "value"},
     TAG_GLOBAL,
     false},
    {"smoothstep",
     TYPE_VEC4,
     {TYPE_VEC4, TYPE_VEC4, TYPE_VEC4, TYPE_VOID},
     {"edge0", "edge1", "value"},
     TAG_GLOBAL,
     false},
    {"smoothstep",
     TYPE_VEC2,
     {TYPE_FLOAT, TYPE_FLOAT, TYPE_VEC2, TYPE_VOID},
     {"edge0", "edge1", "value"},
     TAG_GLOBAL,
     false},
    {"smoothstep",
     TYPE_VEC3,
     {TYPE_FLOAT, TYPE_FLOAT, TYPE_VEC3, TYPE_VOID},
     {"edge0", "edge1", "value"},
     TAG_GLOBAL,
     false},
    {"smoothstep",
     TYPE_VEC4,
     {TYPE_FLOAT, TYPE_FLOAT, TYPE_VEC4, TYPE_VOID},
     {"edge0", "edge1", "value"},
     TAG_GLOBAL,
     false},

    // isnan

    {"isnan", TYPE_BOOL, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"isnan", TYPE_BVEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"isnan", TYPE_BVEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"isnan", TYPE_BVEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // isinf

    {"isinf", TYPE_BOOL, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"isinf", TYPE_BVEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"isinf", TYPE_BVEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"isinf", TYPE_BVEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // floatBitsToInt

    {"floatBitsToInt", TYPE_INT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"floatBitsToInt", TYPE_IVEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"floatBitsToInt", TYPE_IVEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"floatBitsToInt", TYPE_IVEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // floatBitsToUint

    {"floatBitsToUint", TYPE_UINT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"floatBitsToUint", TYPE_UVEC2, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"floatBitsToUint", TYPE_UVEC3, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"floatBitsToUint", TYPE_UVEC4, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // intBitsToFloat

    {"intBitsToFloat", TYPE_FLOAT, {TYPE_INT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"intBitsToFloat", TYPE_VEC2, {TYPE_IVEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"intBitsToFloat", TYPE_VEC3, {TYPE_IVEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"intBitsToFloat", TYPE_VEC4, {TYPE_IVEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // uintBitsToFloat

    {"uintBitsToFloat", TYPE_FLOAT, {TYPE_UINT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"uintBitsToFloat", TYPE_VEC2, {TYPE_UVEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"uintBitsToFloat", TYPE_VEC3, {TYPE_UVEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"uintBitsToFloat", TYPE_VEC4, {TYPE_UVEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // Built-ins - geometric functions.
    // length

    {"length", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"length", TYPE_FLOAT, {TYPE_VEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"length", TYPE_FLOAT, {TYPE_VEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"length", TYPE_FLOAT, {TYPE_VEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // distance

    {"distance", TYPE_FLOAT, {TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"distance", TYPE_FLOAT, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"distance", TYPE_FLOAT, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"distance", TYPE_FLOAT, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    // dot

    {"dot", TYPE_FLOAT, {TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"dot", TYPE_FLOAT, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"dot", TYPE_FLOAT, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"dot", TYPE_FLOAT, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    // cross

    {"cross", TYPE_VEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    // normalize

    {"normalize", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},
    {"normalize", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},
    {"normalize", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},
    {"normalize", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},

    // reflect

    {"reflect", TYPE_VEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"I", "N"}, TAG_GLOBAL, false},
    {"reflect", TYPE_VEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"I", "N"}, TAG_GLOBAL, false},
    {"reflect", TYPE_VEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"I", "N"}, TAG_GLOBAL, false},

    // refract

    {"refract",
     TYPE_VEC2,
     {TYPE_VEC2, TYPE_VEC2, TYPE_FLOAT, TYPE_VOID},
     {"I", "N", "eta"},
     TAG_GLOBAL,
     false},
    {"refract",
     TYPE_VEC3,
     {TYPE_VEC3, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"I", "N", "eta"},
     TAG_GLOBAL,
     false},
    {"refract",
     TYPE_VEC4,
     {TYPE_VEC4, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"I", "N", "eta"},
     TAG_GLOBAL,
     false},

    // faceforward

    {"faceforward",
     TYPE_VEC2,
     {TYPE_VEC2, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"N", "I", "Nref"},
     TAG_GLOBAL,
     false},
    {"faceforward",
     TYPE_VEC3,
     {TYPE_VEC3, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"N", "I", "Nref"},
     TAG_GLOBAL,
     false},
    {"faceforward",
     TYPE_VEC4,
     {TYPE_VEC4, TYPE_VEC4, TYPE_VEC4, TYPE_VOID},
     {"N", "I", "Nref"},
     TAG_GLOBAL,
     false},

    // matrixCompMult

    {"matrixCompMult", TYPE_MAT2, {TYPE_MAT2, TYPE_MAT2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"matrixCompMult", TYPE_MAT3, {TYPE_MAT3, TYPE_MAT3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"matrixCompMult", TYPE_MAT4, {TYPE_MAT4, TYPE_MAT4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    // outerProduct

    {"outerProduct", TYPE_MAT2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"c", "r"}, TAG_GLOBAL, false},
    {"outerProduct", TYPE_MAT3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"c", "r"}, TAG_GLOBAL, false},
    {"outerProduct", TYPE_MAT4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"c", "r"}, TAG_GLOBAL, false},

    // transpose

    {"transpose", TYPE_MAT2, {TYPE_MAT2, TYPE_VOID}, {"m"}, TAG_GLOBAL, false},
    {"transpose", TYPE_MAT3, {TYPE_MAT3, TYPE_VOID}, {"m"}, TAG_GLOBAL, false},
    {"transpose", TYPE_MAT4, {TYPE_MAT4, TYPE_VOID}, {"m"}, TAG_GLOBAL, false},

    // determinant

    {"determinant", TYPE_FLOAT, {TYPE_MAT2, TYPE_VOID}, {"m"}, TAG_GLOBAL, false},
    {"determinant", TYPE_FLOAT, {TYPE_MAT3, TYPE_VOID}, {"m"}, TAG_GLOBAL, false},
    {"determinant", TYPE_FLOAT, {TYPE_MAT4, TYPE_VOID}, {"m"}, TAG_GLOBAL, false},

    // inverse

    {"inverse", TYPE_MAT2, {TYPE_MAT2, TYPE_VOID}, {"m"}, TAG_GLOBAL, false},
    {"inverse", TYPE_MAT3, {TYPE_MAT3, TYPE_VOID}, {"m"}, TAG_GLOBAL, false},
    {"inverse", TYPE_MAT4, {TYPE_MAT4, TYPE_VOID}, {"m"}, TAG_GLOBAL, false},

    // lessThan

    {"lessThan", TYPE_BVEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"lessThan", TYPE_BVEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"lessThan", TYPE_BVEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"lessThan", TYPE_BVEC2, {TYPE_IVEC2, TYPE_IVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"lessThan", TYPE_BVEC3, {TYPE_IVEC3, TYPE_IVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"lessThan", TYPE_BVEC4, {TYPE_IVEC4, TYPE_IVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"lessThan", TYPE_BVEC3, {TYPE_UVEC3, TYPE_UVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"lessThan", TYPE_BVEC4, {TYPE_UVEC4, TYPE_UVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"lessThan", TYPE_BVEC2, {TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    // greaterThan

    {"greaterThan", TYPE_BVEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"greaterThan", TYPE_BVEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"greaterThan", TYPE_BVEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"greaterThan", TYPE_BVEC2, {TYPE_IVEC2, TYPE_IVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"greaterThan", TYPE_BVEC3, {TYPE_IVEC3, TYPE_IVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"greaterThan", TYPE_BVEC4, {TYPE_IVEC4, TYPE_IVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"greaterThan", TYPE_BVEC2, {TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"greaterThan", TYPE_BVEC3, {TYPE_UVEC3, TYPE_UVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"greaterThan", TYPE_BVEC4, {TYPE_UVEC4, TYPE_UVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    // lessThanEqual

    {"lessThanEqual", TYPE_BVEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"lessThanEqual", TYPE_BVEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"lessThanEqual", TYPE_BVEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"lessThanEqual",
     TYPE_BVEC2,
     {TYPE_IVEC2, TYPE_IVEC2, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},
    {"lessThanEqual",
     TYPE_BVEC3,
     {TYPE_IVEC3, TYPE_IVEC3, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},
    {"lessThanEqual",
     TYPE_BVEC4,
     {TYPE_IVEC4, TYPE_IVEC4, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},

    {"lessThanEqual",
     TYPE_BVEC2,
     {TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},
    {"lessThanEqual",
     TYPE_BVEC3,
     {TYPE_UVEC3, TYPE_UVEC3, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},
    {"lessThanEqual",
     TYPE_BVEC4,
     {TYPE_UVEC4, TYPE_UVEC4, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},

    // greaterThanEqual

    {"greaterThanEqual",
     TYPE_BVEC2,
     {TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},
    {"greaterThanEqual",
     TYPE_BVEC3,
     {TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},
    {"greaterThanEqual",
     TYPE_BVEC4,
     {TYPE_VEC4, TYPE_VEC4, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},

    {"greaterThanEqual",
     TYPE_BVEC2,
     {TYPE_IVEC2, TYPE_IVEC2, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},
    {"greaterThanEqual",
     TYPE_BVEC3,
     {TYPE_IVEC3, TYPE_IVEC3, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},
    {"greaterThanEqual",
     TYPE_BVEC4,
     {TYPE_IVEC4, TYPE_IVEC4, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},

    {"greaterThanEqual",
     TYPE_BVEC2,
     {TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},
    {"greaterThanEqual",
     TYPE_BVEC3,
     {TYPE_UVEC3, TYPE_UVEC3, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},
    {"greaterThanEqual",
     TYPE_BVEC4,
     {TYPE_UVEC4, TYPE_UVEC4, TYPE_VOID},
     {"a", "b"},
     TAG_GLOBAL,
     false},

    // equal

    {"equal", TYPE_BVEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"equal", TYPE_BVEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"equal", TYPE_BVEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"equal", TYPE_BVEC2, {TYPE_IVEC2, TYPE_IVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"equal", TYPE_BVEC3, {TYPE_IVEC3, TYPE_IVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"equal", TYPE_BVEC4, {TYPE_IVEC4, TYPE_IVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"equal", TYPE_BVEC2, {TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"equal", TYPE_BVEC3, {TYPE_UVEC3, TYPE_UVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"equal", TYPE_BVEC4, {TYPE_UVEC4, TYPE_UVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"equal", TYPE_BVEC2, {TYPE_BVEC2, TYPE_BVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"equal", TYPE_BVEC3, {TYPE_BVEC3, TYPE_BVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"equal", TYPE_BVEC4, {TYPE_BVEC4, TYPE_BVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    // notEqual

    {"notEqual", TYPE_BVEC2, {TYPE_VEC2, TYPE_VEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"notEqual", TYPE_BVEC3, {TYPE_VEC3, TYPE_VEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"notEqual", TYPE_BVEC4, {TYPE_VEC4, TYPE_VEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"notEqual", TYPE_BVEC2, {TYPE_IVEC2, TYPE_IVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"notEqual", TYPE_BVEC3, {TYPE_IVEC3, TYPE_IVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"notEqual", TYPE_BVEC4, {TYPE_IVEC4, TYPE_IVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"notEqual", TYPE_BVEC2, {TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"notEqual", TYPE_BVEC3, {TYPE_UVEC3, TYPE_UVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"notEqual", TYPE_BVEC4, {TYPE_UVEC4, TYPE_UVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    {"notEqual", TYPE_BVEC2, {TYPE_BVEC2, TYPE_BVEC2, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"notEqual", TYPE_BVEC3, {TYPE_BVEC3, TYPE_BVEC3, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},
    {"notEqual", TYPE_BVEC4, {TYPE_BVEC4, TYPE_BVEC4, TYPE_VOID}, {"a", "b"}, TAG_GLOBAL, false},

    // any

    {"any", TYPE_BOOL, {TYPE_BVEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"any", TYPE_BOOL, {TYPE_BVEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"any", TYPE_BOOL, {TYPE_BVEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // all

    {"all", TYPE_BOOL, {TYPE_BVEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"all", TYPE_BOOL, {TYPE_BVEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"all", TYPE_BOOL, {TYPE_BVEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // not

    {"not", TYPE_BVEC2, {TYPE_BVEC2, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"not", TYPE_BVEC3, {TYPE_BVEC3, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},
    {"not", TYPE_BVEC4, {TYPE_BVEC4, TYPE_VOID}, {"x"}, TAG_GLOBAL, false},

    // Built-ins: texture functions.
    // textureSize

    {"textureSize",
     TYPE_IVEC2,
     {TYPE_SAMPLER2D, TYPE_INT, TYPE_VOID},
     {"sampler", "lod"},
     TAG_GLOBAL,
     false},
    {"textureSize",
     TYPE_IVEC2,
     {TYPE_ISAMPLER2D, TYPE_INT, TYPE_VOID},
     {"sampler", "lod"},
     TAG_GLOBAL,
     false},
    {"textureSize",
     TYPE_IVEC2,
     {TYPE_USAMPLER2D, TYPE_INT, TYPE_VOID},
     {"sampler", "lod"},
     TAG_GLOBAL,
     false},
    {"textureSize",
     TYPE_IVEC3,
     {TYPE_SAMPLER2DARRAY, TYPE_INT, TYPE_VOID},
     {"sampler", "lod"},
     TAG_GLOBAL,
     false},
    {"textureSize",
     TYPE_IVEC3,
     {TYPE_ISAMPLER2DARRAY, TYPE_INT, TYPE_VOID},
     {"sampler", "lod"},
     TAG_GLOBAL,
     false},
    {"textureSize",
     TYPE_IVEC3,
     {TYPE_USAMPLER2DARRAY, TYPE_INT, TYPE_VOID},
     {"sampler", "lod"},
     TAG_GLOBAL,
     false},
    {"textureSize",
     TYPE_IVEC3,
     {TYPE_SAMPLER3D, TYPE_INT, TYPE_VOID},
     {"sampler", "lod"},
     TAG_GLOBAL,
     false},
    {"textureSize",
     TYPE_IVEC3,
     {TYPE_ISAMPLER3D, TYPE_INT, TYPE_VOID},
     {"sampler", "lod"},
     TAG_GLOBAL,
     false},
    {"textureSize",
     TYPE_IVEC3,
     {TYPE_USAMPLER3D, TYPE_INT, TYPE_VOID},
     {"sampler", "lod"},
     TAG_GLOBAL,
     false},
    {"textureSize",
     TYPE_IVEC2,
     {TYPE_SAMPLERCUBE, TYPE_INT, TYPE_VOID},
     {"sampler", "lod"},
     TAG_GLOBAL,
     false},
    {"textureSize",
     TYPE_IVEC2,
     {TYPE_SAMPLERCUBEARRAY, TYPE_INT, TYPE_VOID},
     {"sampler", "lod"},
     TAG_GLOBAL,
     false},

    // texture

    {"texture",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC2, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC2, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC2, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_VEC4,
     {TYPE_SAMPLER2DARRAY, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_VEC4,
     {TYPE_SAMPLER2DARRAY, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_UVEC4,
     {TYPE_USAMPLER2DARRAY, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_UVEC4,
     {TYPE_USAMPLER2DARRAY, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2DARRAY, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2DARRAY, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_VEC4,
     {TYPE_SAMPLER3D, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_VEC4,
     {TYPE_SAMPLER3D, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_UVEC4,
     {TYPE_USAMPLER3D, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_UVEC4,
     {TYPE_USAMPLER3D, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_IVEC4,
     {TYPE_ISAMPLER3D, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_IVEC4,
     {TYPE_ISAMPLER3D, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_VEC4,
     {TYPE_SAMPLERCUBE, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_VEC4,
     {TYPE_SAMPLERCUBE, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_VEC4,
     {TYPE_SAMPLERCUBEARRAY, TYPE_VEC4, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_VEC4,
     {TYPE_SAMPLERCUBEARRAY, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_VEC4,
     {TYPE_SAMPLEREXT, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"texture",
     TYPE_VEC4,
     {TYPE_SAMPLEREXT, TYPE_VEC2, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},

    // textureProj

    {"textureProj",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC4, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC4, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC4, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_VEC4,
     {TYPE_SAMPLER3D, TYPE_VEC4, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_VEC4,
     {TYPE_SAMPLER3D, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_IVEC4,
     {TYPE_ISAMPLER3D, TYPE_VEC4, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_IVEC4,
     {TYPE_ISAMPLER3D, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_UVEC4,
     {TYPE_USAMPLER3D, TYPE_VEC4, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     false},
    {"textureProj",
     TYPE_UVEC4,
     {TYPE_USAMPLER3D, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "bias"},
     TAG_GLOBAL,
     false},

    // textureLod

    {"textureLod",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC2, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureLod",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC2, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureLod",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC2, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureLod",
     TYPE_VEC4,
     {TYPE_SAMPLER2DARRAY, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureLod",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2DARRAY, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureLod",
     TYPE_UVEC4,
     {TYPE_USAMPLER2DARRAY, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureLod",
     TYPE_VEC4,
     {TYPE_SAMPLER3D, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureLod",
     TYPE_IVEC4,
     {TYPE_ISAMPLER3D, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureLod",
     TYPE_UVEC4,
     {TYPE_USAMPLER3D, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureLod",
     TYPE_VEC4,
     {TYPE_SAMPLERCUBE, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureLod",
     TYPE_VEC4,
     {TYPE_SAMPLERCUBEARRAY, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},

    // texelFetch

    {"texelFetch",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_IVEC2, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"texelFetch",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_IVEC2, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"texelFetch",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_IVEC2, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"texelFetch",
     TYPE_VEC4,
     {TYPE_SAMPLER2DARRAY, TYPE_IVEC3, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"texelFetch",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2DARRAY, TYPE_IVEC3, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"texelFetch",
     TYPE_UVEC4,
     {TYPE_USAMPLER2DARRAY, TYPE_IVEC3, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"texelFetch",
     TYPE_VEC4,
     {TYPE_SAMPLER3D, TYPE_IVEC3, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"texelFetch",
     TYPE_IVEC4,
     {TYPE_ISAMPLER3D, TYPE_IVEC3, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"texelFetch",
     TYPE_UVEC4,
     {TYPE_USAMPLER3D, TYPE_IVEC3, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},

    // textureProjLod

    {"textureProjLod",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureProjLod",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureProjLod",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureProjLod",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureProjLod",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC3, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureProjLod",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureProjLod",
     TYPE_VEC4,
     {TYPE_SAMPLER3D, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureProjLod",
     TYPE_IVEC4,
     {TYPE_ISAMPLER3D, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},
    {"textureProjLod",
     TYPE_UVEC4,
     {TYPE_USAMPLER3D, TYPE_VEC4, TYPE_FLOAT, TYPE_VOID},
     {"sampler", "coords", "lod"},
     TAG_GLOBAL,
     false},

    // textureGrad

    {"textureGrad",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC2, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureGrad",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC2, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureGrad",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC2, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureGrad",
     TYPE_VEC4,
     {TYPE_SAMPLER2DARRAY, TYPE_VEC3, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureGrad",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2DARRAY, TYPE_VEC3, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureGrad",
     TYPE_UVEC4,
     {TYPE_USAMPLER2DARRAY, TYPE_VEC3, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureGrad",
     TYPE_VEC4,
     {TYPE_SAMPLER3D, TYPE_VEC3, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureGrad",
     TYPE_IVEC4,
     {TYPE_ISAMPLER3D, TYPE_VEC3, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureGrad",
     TYPE_UVEC4,
     {TYPE_USAMPLER3D, TYPE_VEC3, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureGrad",
     TYPE_VEC4,
     {TYPE_SAMPLERCUBE, TYPE_VEC3, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureGrad",
     TYPE_VEC4,
     {TYPE_SAMPLERCUBEARRAY, TYPE_VEC4, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},

    // textureProjGrad

    {"textureProjGrad",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC3, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureProjGrad",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC4, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureProjGrad",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC3, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureProjGrad",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC4, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureProjGrad",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC3, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureProjGrad",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC4, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureProjGrad",
     TYPE_VEC4,
     {TYPE_SAMPLER3D, TYPE_VEC4, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureProjGrad",
     TYPE_IVEC4,
     {TYPE_ISAMPLER3D, TYPE_VEC4, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},
    {"textureProjGrad",
     TYPE_UVEC4,
     {TYPE_USAMPLER3D, TYPE_VEC4, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords", "dPdx", "dPdy"},
     TAG_GLOBAL,
     false},

    // textureGather

    {"textureGather",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC2, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_VEC4,
     {TYPE_SAMPLER2D, TYPE_VEC2, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "comp"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2D, TYPE_VEC2, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "comp"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_UVEC4,
     {TYPE_USAMPLER2D, TYPE_VEC2, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "comp"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_VEC4,
     {TYPE_SAMPLER2DARRAY, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2DARRAY, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_UVEC4,
     {TYPE_USAMPLER2DARRAY, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_VEC4,
     {TYPE_SAMPLER2DARRAY, TYPE_VEC3, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "comp"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_IVEC4,
     {TYPE_ISAMPLER2DARRAY, TYPE_VEC3, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "comp"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_UVEC4,
     {TYPE_USAMPLER2DARRAY, TYPE_VEC3, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "comp"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_VEC4,
     {TYPE_SAMPLERCUBE, TYPE_VEC3, TYPE_VOID},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureGather",
     TYPE_VEC4,
     {TYPE_SAMPLERCUBE, TYPE_VEC3, TYPE_INT, TYPE_VOID},
     {"sampler", "coords", "comp"},
     TAG_GLOBAL,
     true},

    // textureQueryLod

    {"textureQueryLod",
     TYPE_VEC2,
     {TYPE_SAMPLER2D, TYPE_VEC2},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureQueryLod",
     TYPE_VEC2,
     {TYPE_ISAMPLER2D, TYPE_VEC2},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureQueryLod",
     TYPE_VEC2,
     {TYPE_USAMPLER2D, TYPE_VEC2},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureQueryLod",
     TYPE_VEC2,
     {TYPE_SAMPLER2DARRAY, TYPE_VEC2},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureQueryLod",
     TYPE_VEC2,
     {TYPE_ISAMPLER2DARRAY, TYPE_VEC2},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureQueryLod",
     TYPE_VEC2,
     {TYPE_USAMPLER2DARRAY, TYPE_VEC2},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureQueryLod",
     TYPE_VEC2,
     {TYPE_SAMPLER3D, TYPE_VEC3},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureQueryLod",
     TYPE_VEC2,
     {TYPE_ISAMPLER3D, TYPE_VEC3},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureQueryLod",
     TYPE_VEC2,
     {TYPE_USAMPLER3D, TYPE_VEC3},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},
    {"textureQueryLod",
     TYPE_VEC2,
     {TYPE_SAMPLERCUBE, TYPE_VEC3},
     {"sampler", "coords"},
     TAG_GLOBAL,
     true},

    // textureQueryLevels

    {"textureQueryLevels", TYPE_INT, {TYPE_SAMPLER2D}, {"sampler"}, TAG_GLOBAL, true},
    {"textureQueryLevels", TYPE_INT, {TYPE_ISAMPLER2D}, {"sampler"}, TAG_GLOBAL, true},
    {"textureQueryLevels", TYPE_INT, {TYPE_USAMPLER2D}, {"sampler"}, TAG_GLOBAL, true},
    {"textureQueryLevels", TYPE_INT, {TYPE_SAMPLER2DARRAY}, {"sampler"}, TAG_GLOBAL, true},
    {"textureQueryLevels", TYPE_INT, {TYPE_ISAMPLER2DARRAY}, {"sampler"}, TAG_GLOBAL, true},
    {"textureQueryLevels", TYPE_INT, {TYPE_USAMPLER2DARRAY}, {"sampler"}, TAG_GLOBAL, true},
    {"textureQueryLevels", TYPE_INT, {TYPE_SAMPLER3D}, {"sampler"}, TAG_GLOBAL, true},
    {"textureQueryLevels", TYPE_INT, {TYPE_ISAMPLER3D}, {"sampler"}, TAG_GLOBAL, true},
    {"textureQueryLevels", TYPE_INT, {TYPE_USAMPLER3D}, {"sampler"}, TAG_GLOBAL, true},
    {"textureQueryLevels", TYPE_INT, {TYPE_SAMPLERCUBE}, {"sampler"}, TAG_GLOBAL, true},

    // dFdx

    {"dFdx", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"p"}, TAG_GLOBAL, false},
    {"dFdx", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"p"}, TAG_GLOBAL, false},
    {"dFdx", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"p"}, TAG_GLOBAL, false},
    {"dFdx", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"p"}, TAG_GLOBAL, false},

    // dFdxCoarse

    {"dFdxCoarse", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"dFdxCoarse", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"dFdxCoarse", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"dFdxCoarse", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},

    // dFdxFine

    {"dFdxFine", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"dFdxFine", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"dFdxFine", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"dFdxFine", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},

    // dFdy

    {"dFdy", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"p"}, TAG_GLOBAL, false},
    {"dFdy", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"p"}, TAG_GLOBAL, false},
    {"dFdy", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"p"}, TAG_GLOBAL, false},
    {"dFdy", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"p"}, TAG_GLOBAL, false},

    // dFdyCoarse

    {"dFdyCoarse", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"dFdyCoarse", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"dFdyCoarse", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"dFdyCoarse", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},

    // dFdyFine

    {"dFdyFine", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"dFdyFine", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"dFdyFine", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"dFdyFine", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},

    // fwidth

    {"fwidth", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"p"}, TAG_GLOBAL, false},
    {"fwidth", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"p"}, TAG_GLOBAL, false},
    {"fwidth", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"p"}, TAG_GLOBAL, false},
    {"fwidth", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"p"}, TAG_GLOBAL, false},

    // fwidthCoarse

    {"fwidthCoarse", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"fwidthCoarse", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"fwidthCoarse", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"fwidthCoarse", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},

    // fwidthFine

    {"fwidthFine", TYPE_FLOAT, {TYPE_FLOAT, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"fwidthFine", TYPE_VEC2, {TYPE_VEC2, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"fwidthFine", TYPE_VEC3, {TYPE_VEC3, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},
    {"fwidthFine", TYPE_VEC4, {TYPE_VEC4, TYPE_VOID}, {"p"}, TAG_GLOBAL, true},

    // Sub-functions.
    // array

    {"length", TYPE_INT, {TYPE_VOID}, {""}, TAG_ARRAY, false},

    // Modern functions.
    // fma

    {"fma",
     TYPE_FLOAT,
     {TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID},
     {"a", "b", "c"},
     TAG_GLOBAL,
     true},
    {"fma",
     TYPE_VEC2,
     {TYPE_VEC2, TYPE_VEC2, TYPE_VEC2, TYPE_VOID},
     {"a", "b", "c"},
     TAG_GLOBAL,
     true},
    {"fma",
     TYPE_VEC3,
     {TYPE_VEC3, TYPE_VEC3, TYPE_VEC3, TYPE_VOID},
     {"a", "b", "c"},
     TAG_GLOBAL,
     true},
    {"fma",
     TYPE_VEC4,
     {TYPE_VEC4, TYPE_VEC4, TYPE_VEC4, TYPE_VOID},
     {"a", "b", "c"},
     TAG_GLOBAL,
     true},

    // Packing/Unpacking functions.

    {"packHalf2x16", TYPE_UINT, {TYPE_VEC2, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},
    {"packUnorm2x16", TYPE_UINT, {TYPE_VEC2, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},
    {"packSnorm2x16", TYPE_UINT, {TYPE_VEC2, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},
    {"packUnorm4x8", TYPE_UINT, {TYPE_VEC4, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},
    {"packSnorm4x8", TYPE_UINT, {TYPE_VEC4, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},

    {"unpackHalf2x16", TYPE_VEC2, {TYPE_UINT, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},
    {"unpackUnorm2x16", TYPE_VEC2, {TYPE_UINT, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},
    {"unpackSnorm2x16", TYPE_VEC2, {TYPE_UINT, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},
    {"unpackUnorm4x8", TYPE_VEC4, {TYPE_UINT, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},
    {"unpackSnorm4x8", TYPE_VEC4, {TYPE_UINT, TYPE_VOID}, {"v"}, TAG_GLOBAL, false},

    // bitfieldExtract

    {"bitfieldExtract",
     TYPE_INT,
     {TYPE_INT, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"value", "offset", "bits"},
     TAG_GLOBAL,
     true},
    {"bitfieldExtract",
     TYPE_IVEC2,
     {TYPE_IVEC2, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"value", "offset", "bits"},
     TAG_GLOBAL,
     true},
    {"bitfieldExtract",
     TYPE_IVEC3,
     {TYPE_IVEC3, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"value", "offset", "bits"},
     TAG_GLOBAL,
     true},
    {"bitfieldExtract",
     TYPE_IVEC4,
     {TYPE_IVEC4, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"value", "offset", "bits"},
     TAG_GLOBAL,
     true},

    {"bitfieldExtract",
     TYPE_UINT,
     {TYPE_UINT, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"value", "offset", "bits"},
     TAG_GLOBAL,
     true},
    {"bitfieldExtract",
     TYPE_UVEC2,
     {TYPE_UVEC2, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"value", "offset", "bits"},
     TAG_GLOBAL,
     true},
    {"bitfieldExtract",
     TYPE_UVEC3,
     {TYPE_UVEC3, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"value", "offset", "bits"},
     TAG_GLOBAL,
     true},
    {"bitfieldExtract",
     TYPE_UVEC4,
     {TYPE_UVEC4, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"value", "offset", "bits"},
     TAG_GLOBAL,
     true},

    // bitfieldInsert

    {"bitfieldInsert",
     TYPE_INT,
     {TYPE_INT, TYPE_INT, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"base", "insert", "offset", "bits"},
     TAG_GLOBAL,
     true},
    {"bitfieldInsert",
     TYPE_IVEC2,
     {TYPE_IVEC2, TYPE_IVEC2, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"base", "insert", "offset", "bits"},
     TAG_GLOBAL,
     true},
    {"bitfieldInsert",
     TYPE_IVEC3,
     {TYPE_IVEC3, TYPE_IVEC3, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"base", "insert", "offset", "bits"},
     TAG_GLOBAL,
     true},
    {"bitfieldInsert",
     TYPE_IVEC4,
     {TYPE_IVEC4, TYPE_IVEC4, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"base", "insert", "offset", "bits"},
     TAG_GLOBAL,
     true},

    {"bitfieldInsert",
     TYPE_UINT,
     {TYPE_UINT, TYPE_UINT, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"base", "insert", "offset", "bits"},
     TAG_GLOBAL,
     true},
    {"bitfieldInsert",
     TYPE_UVEC2,
     {TYPE_UVEC2, TYPE_UVEC2, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"base", "insert", "offset", "bits"},
     TAG_GLOBAL,
     true},
    {"bitfieldInsert",
     TYPE_UVEC3,
     {TYPE_UVEC3, TYPE_UVEC3, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"base", "insert", "offset", "bits"},
     TAG_GLOBAL,
     true},
    {"bitfieldInsert",
     TYPE_UVEC4,
     {TYPE_UVEC4, TYPE_UVEC4, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"base", "insert", "offset", "bits"},
     TAG_GLOBAL,
     true},

    // bitfieldReverse

    {"bitfieldReverse", TYPE_INT, {TYPE_INT, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"bitfieldReverse", TYPE_IVEC2, {TYPE_IVEC2, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"bitfieldReverse", TYPE_IVEC3, {TYPE_IVEC3, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"bitfieldReverse", TYPE_IVEC4, {TYPE_IVEC4, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},

    {"bitfieldReverse", TYPE_UINT, {TYPE_UINT, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"bitfieldReverse", TYPE_UVEC2, {TYPE_UVEC2, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"bitfieldReverse", TYPE_UVEC3, {TYPE_UVEC3, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"bitfieldReverse", TYPE_UVEC4, {TYPE_UVEC4, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},

    // bitCount

    {"bitCount", TYPE_INT, {TYPE_INT, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"bitCount", TYPE_IVEC2, {TYPE_IVEC2, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"bitCount", TYPE_IVEC3, {TYPE_IVEC3, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"bitCount", TYPE_IVEC4, {TYPE_IVEC4, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},

    {"bitCount", TYPE_UINT, {TYPE_UINT, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"bitCount", TYPE_UVEC2, {TYPE_UVEC2, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"bitCount", TYPE_UVEC3, {TYPE_UVEC3, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"bitCount", TYPE_UVEC4, {TYPE_UVEC4, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},

    // findLSB

    {"findLSB", TYPE_INT, {TYPE_INT, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"findLSB", TYPE_IVEC2, {TYPE_IVEC2, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"findLSB", TYPE_IVEC3, {TYPE_IVEC3, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"findLSB", TYPE_IVEC4, {TYPE_IVEC4, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},

    {"findLSB", TYPE_UINT, {TYPE_UINT, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"findLSB", TYPE_UVEC2, {TYPE_UVEC2, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"findLSB", TYPE_UVEC3, {TYPE_UVEC3, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"findLSB", TYPE_UVEC4, {TYPE_UVEC4, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},

    // findMSB

    {"findMSB", TYPE_INT, {TYPE_INT, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"findMSB", TYPE_IVEC2, {TYPE_IVEC2, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"findMSB", TYPE_IVEC3, {TYPE_IVEC3, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"findMSB", TYPE_IVEC4, {TYPE_IVEC4, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},

    {"findMSB", TYPE_UINT, {TYPE_UINT, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"findMSB", TYPE_UVEC2, {TYPE_UVEC2, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"findMSB", TYPE_UVEC3, {TYPE_UVEC3, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},
    {"findMSB", TYPE_UVEC4, {TYPE_UVEC4, TYPE_VOID}, {"value"}, TAG_GLOBAL, true},

    // umulExtended

    {"umulExtended",
     TYPE_VOID,
     {TYPE_UINT, TYPE_UINT, TYPE_UINT, TYPE_UINT, TYPE_VOID},
     {"x", "y", "msb", "lsb"},
     TAG_GLOBAL,
     true},
    {"umulExtended",
     TYPE_VOID,
     {TYPE_UVEC2, TYPE_UVEC2, TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID},
     {"x", "y", "msb", "lsb"},
     TAG_GLOBAL,
     true},
    {"umulExtended",
     TYPE_VOID,
     {TYPE_UVEC3, TYPE_UVEC3, TYPE_UVEC3, TYPE_UVEC3, TYPE_VOID},
     {"x", "y", "msb", "lsb"},
     TAG_GLOBAL,
     true},
    {"umulExtended",
     TYPE_VOID,
     {TYPE_UVEC4, TYPE_UVEC4, TYPE_UVEC4, TYPE_UVEC4, TYPE_VOID},
     {"x", "y", "msb", "lsb"},
     TAG_GLOBAL,
     true},

    // imulExtended

    {"imulExtended",
     TYPE_VOID,
     {TYPE_INT, TYPE_INT, TYPE_INT, TYPE_INT, TYPE_VOID},
     {"x", "y", "msb", "lsb"},
     TAG_GLOBAL,
     true},
    {"imulExtended",
     TYPE_VOID,
     {TYPE_IVEC2, TYPE_IVEC2, TYPE_IVEC2, TYPE_IVEC2, TYPE_VOID},
     {"x", "y", "msb", "lsb"},
     TAG_GLOBAL,
     true},
    {"imulExtended",
     TYPE_VOID,
     {TYPE_IVEC3, TYPE_IVEC3, TYPE_IVEC3, TYPE_IVEC3, TYPE_VOID},
     {"x", "y", "msb", "lsb"},
     TAG_GLOBAL,
     true},
    {"imulExtended",
     TYPE_VOID,
     {TYPE_IVEC4, TYPE_IVEC4, TYPE_IVEC4, TYPE_IVEC4, TYPE_VOID},
     {"x", "y", "msb", "lsb"},
     TAG_GLOBAL,
     true},

    // uaddCarry

    {"uaddCarry",
     TYPE_UINT,
     {TYPE_UINT, TYPE_UINT, TYPE_UINT, TYPE_VOID},
     {"x", "y", "carry"},
     TAG_GLOBAL,
     true},
    {"uaddCarry",
     TYPE_UVEC2,
     {TYPE_UVEC2, TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID},
     {"x", "y", "carry"},
     TAG_GLOBAL,
     true},
    {"uaddCarry",
     TYPE_UVEC3,
     {TYPE_UVEC3, TYPE_UVEC3, TYPE_UVEC3, TYPE_VOID},
     {"x", "y", "carry"},
     TAG_GLOBAL,
     true},
    {"uaddCarry",
     TYPE_UVEC4,
     {TYPE_UVEC4, TYPE_UVEC4, TYPE_UVEC4, TYPE_VOID},
     {"x", "y", "carry"},
     TAG_GLOBAL,
     true},

    // usubBorrow

    {"usubBorrow",
     TYPE_UINT,
     {TYPE_UINT, TYPE_UINT, TYPE_UINT, TYPE_VOID},
     {"x", "y", "borrow"},
     TAG_GLOBAL,
     true},
    {"usubBorrow",
     TYPE_UVEC2,
     {TYPE_UVEC2, TYPE_UVEC2, TYPE_UVEC2, TYPE_VOID},
     {"x", "y", "borrow"},
     TAG_GLOBAL,
     true},
    {"usubBorrow",
     TYPE_UVEC3,
     {TYPE_UVEC3, TYPE_UVEC3, TYPE_UVEC3, TYPE_VOID},
     {"x", "y", "borrow"},
     TAG_GLOBAL,
     true},
    {"usubBorrow",
     TYPE_UVEC4,
     {TYPE_UVEC4, TYPE_UVEC4, TYPE_UVEC4, TYPE_VOID},
     {"x", "y", "borrow"},
     TAG_GLOBAL,
     true},

    // ldexp

    {"ldexp", TYPE_FLOAT, {TYPE_FLOAT, TYPE_INT, TYPE_VOID}, {"x", "exp"}, TAG_GLOBAL, true},
    {"ldexp", TYPE_VEC2, {TYPE_VEC2, TYPE_IVEC2, TYPE_VOID}, {"x", "exp"}, TAG_GLOBAL, true},
    {"ldexp", TYPE_VEC3, {TYPE_VEC3, TYPE_IVEC3, TYPE_VOID}, {"x", "exp"}, TAG_GLOBAL, true},
    {"ldexp", TYPE_VEC4, {TYPE_VEC4, TYPE_IVEC4, TYPE_VOID}, {"x", "exp"}, TAG_GLOBAL, true},

    // frexp

    {"frexp", TYPE_FLOAT, {TYPE_FLOAT, TYPE_INT, TYPE_VOID}, {"x", "exp"}, TAG_GLOBAL, true},
    {"frexp", TYPE_VEC2, {TYPE_VEC2, TYPE_IVEC2, TYPE_VOID}, {"x", "exp"}, TAG_GLOBAL, true},
    {"frexp", TYPE_VEC3, {TYPE_VEC3, TYPE_IVEC3, TYPE_VOID}, {"x", "exp"}, TAG_GLOBAL, true},
    {"frexp", TYPE_VEC4, {TYPE_VEC4, TYPE_IVEC4, TYPE_VOID}, {"x", "exp"}, TAG_GLOBAL, true},

    {nullptr, TYPE_VOID, {TYPE_VOID}, {""}, TAG_GLOBAL, false}};

// The names of the built-in functions every shader mode has, built once on first use (Godot builds
// and clears it as the first parser is made and the last destroyed, which is not thread-safe).
const std::unordered_set<std::string> &ShaderLanguage::GlobalFuncSet() {
    static const std::unordered_set<std::string> kGlobalFuncSet = [] {
        std::unordered_set<std::string> names;
        for (int idx = 0; ShaderLanguage::m_BuiltinFuncDefs[idx].name != nullptr; idx++) {
            if (ShaderLanguage::m_BuiltinFuncDefs[idx].tag == ShaderLanguage::TAG_GLOBAL) {
                names.insert(ShaderLanguage::m_BuiltinFuncDefs[idx].name);
            }
        }
        return names;
    }();
    return kGlobalFuncSet;
}

const ShaderLanguage::BuiltinFuncOutArgs ShaderLanguage::m_BuiltinFuncOutArgs[] = {
    {"modf", {1, -1}},      {"umulExtended", {2, 3}}, {"imulExtended", {2, 3}},
    {"uaddCarry", {2, -1}}, {"usubBorrow", {2, -1}},  {"ldexp", {1, -1}},
    {"frexp", {1, -1}},     {nullptr, {0, -1}}};

const ShaderLanguage::BuiltinFuncConstArgs ShaderLanguage::m_BuiltinFuncConstArgs[] = {
    {"textureGather", 2, 0, 3}, {nullptr, 0, 0, 0}};

const ShaderLanguage::BuiltinEntry ShaderLanguage::m_FragOnlyFuncDefs[] = {
    {"dFdx"},       {"dFdxCoarse"},      {"dFdxFine"}, {"dFdy"},
    {"dFdyCoarse"}, {"dFdyFine"},        {"fwidth"},   {"fwidthCoarse"},
    {"fwidthFine"}, {"textureQueryLod"}, {nullptr}};

const ShaderLanguage::BuiltinEntry ShaderLanguage::m_BuiltinVectorizedConstructors[] = {
    {"vec2"},  {"vec3"},  {"vec4"},  {"ivec2"}, {"ivec3"}, {"ivec4"}, {"uvec2"}, {"uvec3"},
    {"uvec4"}, {"bvec2"}, {"bvec3"}, {"bvec4"}, {"mat2"},  {"mat3"},  {"mat4"},  {nullptr}};

bool ShaderLanguage::m_IsConstSuffixLutInitialized = false;

bool ShaderLanguage::ValidateFunctionCall(BlockNode *inBlock, const FunctionInfo &functionInfo,
                                          OperatorNode *func, DataType *outRetType,
                                          std::string *outRetTypeStr, bool *outIsCustomFunction) {
    RUNIC_SHADER_FAIL_COND_V(func->op != OP_CALL && func->op != OP_CONSTRUCT, false);

    std::vector<DataType> args;
    std::vector<std::string> args2;
    std::vector<int> args3;

    RUNIC_SHADER_FAIL_COND_V(func->arguments[0]->type != Node::NODE_TYPE_VARIABLE, false);

    std::string name = static_cast<VariableNode *>(func->arguments[0])->name;
    std::string rname =
        static_cast<VariableNode *>(func->arguments[0])->rname;

    for (int i = 1; i < std::ssize(func->arguments); i++) {
        args.push_back(func->arguments[i]->GetDatatype());
        args2.push_back(func->arguments[i]->GetDatatypeName());
        args3.push_back(func->arguments[i]->GetArraySize());
    }

    int argcount = args.size();

    if (m_Stages) {
        // Stage functions can be used in custom functions as well, that why need to check them all.
        for (const auto &E : *m_Stages) {
            if (E.second.stageFunctions.contains(name)) {
                // Stage-based function.
                const StageFunctionInfo &sf = E.second.stageFunctions.at(name);
                if (argcount != std::ssize(sf.arguments)) {
                    SetError(std::format("Invalid number of arguments when calling stage function "
                                         "'{}', which expects {} argument(s).",
                                         std::string(name), sf.arguments.size()));
                    return false;
                }
                // Validate arguments.
                for (int i = 0; i < argcount; i++) {
                    if (args[i] != sf.arguments[i].type) {
                        SetError(std::format("Invalid argument type when calling stage function "
                                             "'{}', type expected is '{}'.",
                                             std::string(name),
                                             GetDatatypeName(sf.arguments[i].type)));
                        return false;
                    }
                }

                if (outRetType) {
                    *outRetType = sf.returnType;
                }
                if (outRetTypeStr) {
                    *outRetTypeStr = "";
                }
                return true;
            }
        }
    }

    bool failedBuiltin = false;
    bool unsupportedBuiltin = false;
    int builtinIdx = 0;

    if (argcount <= 4) {
        // Test builtins.
        int idx = 0;
        int fullMatchIndex = 0;

        while (m_BuiltinFuncDefs[idx].name) {
            if (m_CompletionClass != m_BuiltinFuncDefs[idx].tag) {
                idx++;
                continue;
            }

            if (name == m_BuiltinFuncDefs[idx].name) {
                bool fail = false;

                for (int i = 0; i < argcount; i++) {
                    if (args[i] != m_BuiltinFuncDefs[idx].args[i]) {
                        fail = true;
                        break;
                    }
                }

                if (!fail) {
                    // Full match.
                    fullMatchIndex = idx;
                    break;
                }
            }

            idx++;
        }
        idx = fullMatchIndex;

        while (m_BuiltinFuncDefs[idx].name) {
            if (m_CompletionClass != m_BuiltinFuncDefs[idx].tag) {
                idx++;
                continue;
            }

            if (name == m_BuiltinFuncDefs[idx].name) {
                failedBuiltin = true;
                bool fail = false;
                for (int i = 0; i < argcount; i++) {
                    if (func->arguments[i + 1]->type == Node::NODE_TYPE_ARRAY) {
                        const ArrayNode *anode =
                            static_cast<const ArrayNode *>(func->arguments[i + 1]);
                        if (anode->callExpression == nullptr && !anode->IsIndexed()) {
                            fail = true;
                            break;
                        }
                    }

                    bool converted = false;
                    if (GetScalarType(args[i]) == args[i]) {
                        if (func->arguments[i + 1]->type == Node::NODE_TYPE_CONSTANT) {
                            if (ConvertConstant(static_cast<ConstantNode *>(func->arguments[i + 1]),
                                                m_BuiltinFuncDefs[idx].args[i], nullptr,
                                                IsBuiltinVecConstructor(name))) {
                                converted = true;
                            }
                        } else if (func->arguments[i + 1]->type == Node::NODE_TYPE_OPERATOR) {
                            if (ConvertOperator(static_cast<OperatorNode *>(func->arguments[i + 1]),
                                                m_BuiltinFuncDefs[idx].args[i], nullptr,
                                                IsBuiltinVecConstructor(name))) {
                                converted = true;
                            }
                        }
                    }
                    if (!converted && args[i] != m_BuiltinFuncDefs[idx].args[i]) {
                        fail = true;
                        break;
                    }
                }

                if (!fail) {
                    if (kLowEndRenderer) {
                        if (m_BuiltinFuncDefs[idx].highEnd) {
                            fail = true;
                            unsupportedBuiltin = true;
                            builtinIdx = idx;
                        }
                    }
                }

                if (!fail && argcount < 4 && m_BuiltinFuncDefs[idx].args[argcount] != TYPE_VOID) {
                    fail = true; // Make sure the number of arguments matches.
                }

                if (!fail) {
                    {
                        int constargIdx = 0;
                        while (m_BuiltinFuncConstArgs[constargIdx].name) {
                            if (std::string(name) == m_BuiltinFuncConstArgs[constargIdx].name) {
                                int arg = m_BuiltinFuncConstArgs[constargIdx].arg + 1;
                                if (std::ssize(func->arguments) <= arg) {
                                    break;
                                }

                                int min = m_BuiltinFuncConstArgs[constargIdx].min;
                                int max = m_BuiltinFuncConstArgs[constargIdx].max;

                                bool error = false;
                                std::vector<Scalar> values =
                                    GetNodeValues(inBlock, functionInfo, func->arguments[arg]);
                                if (func->arguments[arg]->GetDatatype() == TYPE_INT &&
                                    !values.empty()) {
                                    if (values[0].sint < min || values[0].sint > max) {
                                        error = true;
                                    }
                                } else {
                                    error = true;
                                }

                                if (error) {
                                    SetError(std::format(
                                        "Expected integer constant within [{}..{}] range.", min,
                                        max));
                                    return false;
                                }
                            }
                            constargIdx++;
                        }
                    }

                    // Make sure it's not an out argument used in the wrong way.
                    int outargIdx = 0;
                    while (m_BuiltinFuncOutArgs[outargIdx].name) {
                        if (std::string(name) == m_BuiltinFuncOutArgs[outargIdx].name) {
                            for (int arg = 0; arg < BuiltinFuncOutArgs::MAX_ARGS; arg++) {
                                int argIdx = m_BuiltinFuncOutArgs[outargIdx].arguments[arg];
                                if (argIdx == -1) {
                                    break;
                                }
                                if (argIdx < argcount) {
                                    if (func->arguments[argIdx + 1]->type !=
                                            Node::NODE_TYPE_VARIABLE &&
                                        func->arguments[argIdx + 1]->type !=
                                            Node::NODE_TYPE_MEMBER &&
                                        func->arguments[argIdx + 1]->type !=
                                            Node::NODE_TYPE_ARRAY) {
                                        SetError(std::format("Argument {} of function '{}' is not "
                                                             "a variable, array, or member.",
                                                             argIdx + 1, std::string(name)));
                                        return false;
                                    }

                                    if (func->arguments[argIdx + 1]->type ==
                                        Node::NODE_TYPE_ARRAY) {
                                        ArrayNode *mn =
                                            static_cast<ArrayNode *>(func->arguments[argIdx + 1]);
                                        if (mn->isConst) {
                                            fail = true;
                                        }
                                    } else if (func->arguments[argIdx + 1]->type ==
                                               Node::NODE_TYPE_MEMBER) {
                                        MemberNode *mn =
                                            static_cast<MemberNode *>(func->arguments[argIdx + 1]);
                                        if (mn->basetypeConst) {
                                            fail = true;
                                        }
                                    } else { // TYPE_VARIABLE
                                        VariableNode *vn = static_cast<VariableNode *>(
                                            func->arguments[argIdx + 1]);
                                        if (vn->isConst) {
                                            fail = true;
                                        } else {
                                            std::string varname = vn->name;
                                            if (m_Shader->uniforms.contains(varname)) {
                                                fail = true;
                                            } else {
                                                if (m_Shader->varyings.contains(varname)) {
                                                    SetError(
                                                        std::format("Varyings cannot be passed "
                                                                    "for the '{}' parameter.",
                                                                    "out"));
                                                    return false;
                                                }
                                                if (functionInfo.builtIns.contains(varname)) {
                                                    BuiltInInfo info =
                                                        functionInfo.builtIns.at(varname);
                                                    if (info.constant) {
                                                        fail = true;
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    if (fail) {
                                        SetError(std::format("A constant value cannot be passed "
                                                             "for the '{}' parameter.",
                                                             "out"));
                                        return false;
                                    }

                                    std::string varName;
                                    if (func->arguments[argIdx + 1]->type ==
                                        Node::NODE_TYPE_ARRAY) {
                                        varName = static_cast<const ArrayNode *>(
                                                      func->arguments[argIdx + 1])
                                                      ->name;
                                    } else if (func->arguments[argIdx + 1]->type ==
                                               Node::NODE_TYPE_MEMBER) {
                                        Node *n = static_cast<const MemberNode *>(
                                                      func->arguments[argIdx + 1])
                                                      ->owner;
                                        while (n->type == Node::NODE_TYPE_MEMBER) {
                                            n = static_cast<const MemberNode *>(n)->owner;
                                        }
                                        if (n->type != Node::NODE_TYPE_VARIABLE &&
                                            n->type != Node::NODE_TYPE_ARRAY) {
                                            SetError(
                                                std::format("Argument {} of function '{}' is not "
                                                            "a variable, array, or member.",
                                                            argIdx + 1, std::string(name)));
                                            return false;
                                        }
                                        if (n->type == Node::NODE_TYPE_VARIABLE) {
                                            varName = static_cast<const VariableNode *>(n)->name;
                                        } else { // TYPE_ARRAY
                                            varName = static_cast<const ArrayNode *>(n)->name;
                                        }
                                    } else { // TYPE_VARIABLE
                                        varName = static_cast<const VariableNode *>(
                                                      func->arguments[argIdx + 1])
                                                      ->name;
                                    }
                                    const BlockNode *b = inBlock;
                                    bool valid = false;
                                    while (b) {
                                        if (b->variables.contains(varName) ||
                                            functionInfo.builtIns.contains(varName)) {
                                            valid = true;
                                            break;
                                        }
                                        if (b->parentFunction) {
                                            for (int i = 0;
                                                 i < std::ssize(b->parentFunction->arguments);
                                                 i++) {
                                                if (b->parentFunction->arguments[i].name ==
                                                    varName) {
                                                    valid = true;
                                                    break;
                                                }
                                            }
                                        }
                                        b = b->parentBlock;
                                    }

                                    if (!valid) {
                                        SetError(std::format(
                                            "Argument {} of function '{}' can only take a local "
                                            "variable, array, or member.",
                                            argIdx + 1, std::string(name)));
                                        return false;
                                    }
                                }
                            }
                        }
                        outargIdx++;
                    }
                    // Implicitly convert values if possible.
                    for (int i = 0; i < argcount; i++) {
                        if (GetScalarType(args[i]) != args[i] ||
                            args[i] == m_BuiltinFuncDefs[idx].args[i] ||
                            func->arguments[i + 1]->type != Node::NODE_TYPE_CONSTANT) {
                            // Can't do implicit conversion here.
                            continue;
                        }

                        // This is an implicit conversion.
                        ConstantNode *constant =
                            static_cast<ConstantNode *>(func->arguments[i + 1]);
                        ConstantNode *conversion = AllocNode<ConstantNode>();

                        conversion->datatype = m_BuiltinFuncDefs[idx].args[i];
                        conversion->values.resize(1);

                        ConvertConstant(constant, m_BuiltinFuncDefs[idx].args[i],
                                        conversion->values.data());
                        func->arguments[i + 1] = conversion;
                    }

                    if (outRetType) {
                        *outRetType = m_BuiltinFuncDefs[idx].rettype;
                    }

                    return true;
                }
            }

            idx++;
        }
    }

    if (unsupportedBuiltin) {
        std::string arglist = "";
        for (int i = 0; i < argcount; i++) {
            if (i > 0) {
                arglist += ", ";
            }
            arglist += GetDatatypeName(m_BuiltinFuncDefs[builtinIdx].args[i]);
        }

        SetError(
            std::format("Built-in function \"{}({})\" is only supported on high-end platforms.",
                        std::string(name), arglist));
        return false;
    }

    if (failedBuiltin) {
        std::string argList;
        for (int i = 0; i < argcount; i++) {
            if (i > 0) {
                argList += ",";
            }

            std::string argName;
            if (args[i] == TYPE_STRUCT) {
                argName = args2[i];
            } else {
                argName = GetDatatypeName(args[i]);
            }
            if (args3[i] > 0) {
                argName += "[";
                argName += std::to_string(args3[i]);
                argName += "]";
            }
            argList += argName;
        }
        SetError(std::format("Invalid arguments for the built-in function: \"{}({})\".",
                             std::string(name), argList));
        return false;
    }

    // try existing functions..

    std::string excludeFunction;
    BlockNode *block = inBlock;

    while (block) {
        if (block->parentFunction) {
            excludeFunction = block->parentFunction->name;
        }
        block = block->parentBlock;
    }

    if (name == excludeFunction) {
        SetError("Recursion is not allowed.");
        return false;
    }

    int lastArgCount = 0;
    bool exists = false;
    std::string argList = "";
    bool overloadFail = false;
    struct OverloadErrorInfo {
        std::string argList;
        int index = 0;
        std::string funcArgName;
        std::string argName;
    };
    std::vector<OverloadErrorInfo> overloadErrors;

    for (int i = 0; i < std::ssize(m_Shader->vfunctions); i++) {
        if (rname != m_Shader->vfunctions[i].rname) {
            continue;
        }
        exists = true;

        if (!m_Shader->vfunctions[i].callable) {
            SetError(
                std::format("Function '{}' can't be called from source code.", std::string(name)));
            return false;
        }

        FunctionNode *pfunc = m_Shader->vfunctions[i].function;
        argList.clear();
        for (int j = 0; j < std::ssize(pfunc->arguments); j++) {
            if (j > 0) {
                argList += ", ";
            }
            std::string funcArgName;
            if (pfunc->arguments[j].type == TYPE_STRUCT) {
                funcArgName = pfunc->arguments[j].structName;
            } else {
                funcArgName = GetDatatypeName(pfunc->arguments[j].type);
            }
            if (pfunc->arguments[j].arraySize > 0) {
                funcArgName += "[";
                funcArgName += std::to_string(pfunc->arguments[j].arraySize);
                funcArgName += "]";
            }
            argList += funcArgName;
        }

        if (std::ssize(pfunc->arguments) != std::ssize(args)) {
            lastArgCount = std::ssize(pfunc->arguments);
            continue;
        }

        bool fail = false;
        bool useConstantConversion = m_FunctionOverloadCount[rname] == 0;

        for (int j = 0; j < std::ssize(args); j++) {
            if (useConstantConversion && GetScalarType(args[j]) == args[j] &&
                func->arguments[j + 1]->type == Node::NODE_TYPE_CONSTANT && args3[j] == 0 &&
                ConvertConstant(static_cast<ConstantNode *>(func->arguments[j + 1]),
                                pfunc->arguments[j].type)) {
                // all good, but it needs implicit conversion later
            } else if (args[j] != pfunc->arguments[j].type ||
                       (args[j] == TYPE_STRUCT && args2[j] != pfunc->arguments[j].structName) ||
                       args3[j] != pfunc->arguments[j].arraySize) {
                std::string funcArgName;
                if (pfunc->arguments[j].type == TYPE_STRUCT) {
                    funcArgName = pfunc->arguments[j].structName;
                } else {
                    funcArgName = GetDatatypeName(pfunc->arguments[j].type);
                }
                if (pfunc->arguments[j].arraySize > 0) {
                    funcArgName += "[";
                    funcArgName += std::to_string(pfunc->arguments[j].arraySize);
                    funcArgName += "]";
                }
                std::string argName;
                if (args[j] == TYPE_STRUCT) {
                    argName = args2[j];
                } else {
                    argName = GetDatatypeName(args[j]);
                }
                if (args3[j] > 0) {
                    argName += "[";
                    argName += std::to_string(args3[j]);
                    argName += "]";
                }

                fail = true;
                OverloadErrorInfo errInfo;
                errInfo.argList = argList;
                errInfo.index = j + 1;
                errInfo.funcArgName = funcArgName;
                errInfo.argName = argName;
                overloadErrors.push_back(errInfo);
                overloadFail = true;
                break;
            } else {
                overloadFail = false;
            }
        }

        if (!fail) {
            // implicitly convert values if possible
            for (int k = 0; k < std::ssize(args); k++) {
                if (GetScalarType(args[k]) != args[k] || args[k] == pfunc->arguments[k].type ||
                    func->arguments[k + 1]->type != Node::NODE_TYPE_CONSTANT) {
                    // can't do implicit conversion here
                    continue;
                }

                // this is an implicit conversion
                ConstantNode *constant = static_cast<ConstantNode *>(func->arguments[k + 1]);
                ConstantNode *conversion = AllocNode<ConstantNode>();

                conversion->datatype = pfunc->arguments[k].type;
                conversion->values.resize(1);

                ConvertConstant(constant, pfunc->arguments[k].type, conversion->values.data());
                func->arguments[k + 1] = conversion;
            }

            if (outRetType) {
                *outRetType = pfunc->returnType;
                if (pfunc->returnType == TYPE_STRUCT) {
                    *outRetTypeStr = pfunc->returnStructName;
                }
            }

            if (outIsCustomFunction) {
                *outIsCustomFunction = true;
            }
            return true;
        }
    }
    if (overloadFail) {
        std::string errStr;
        if (std::ssize(overloadErrors) == 1) {
            const OverloadErrorInfo &errInfo = overloadErrors[0];
            errStr = std::format(
                "No matching function for \"{}({})\" call: argument {} should be {} but is {}.",
                std::string(rname), errInfo.argList, errInfo.index, errInfo.funcArgName,
                errInfo.argName);
        } else {
            errStr = std::format("No matching function for \"{}\" call:", std::string(rname));
            for (const OverloadErrorInfo &errInfo : overloadErrors) {
                errStr += "\n\t" + std::format("candidate function \"{}({})\" not viable, "
                                               "argument {} should be {} but is {}.",
                                               std::string(rname), errInfo.argList, errInfo.index,
                                               errInfo.funcArgName, errInfo.argName);
            }
        }
        SetError(errStr);
    }

    if (exists) {
        if (lastArgCount > std::ssize(args)) {
            SetError(std::format(
                "Too few arguments for \"{}({})\" call. Expected at least {} but received {}.",
                std::string(rname), argList, lastArgCount, args.size()));
        } else if (lastArgCount < std::ssize(args)) {
            SetError(std::format(
                "Too many arguments for \"{}({})\" call. Expected at most {} but received {}.",
                std::string(rname), argList, lastArgCount, args.size()));
        }
    }

    return false;
}

bool ShaderLanguage::CompareDatatypes(DataType datatypeA, std::string datatypeNameA, int arraySizeA,
                                      DataType datatypeB, std::string datatypeNameB,
                                      int arraySizeB) {
    bool result = true;

    if (datatypeA == TYPE_STRUCT || datatypeB == TYPE_STRUCT) {
        if (datatypeNameA != datatypeNameB) {
            result = false;
        }
    } else {
        if (datatypeA != datatypeB) {
            result = false;
        }
    }

    if (arraySizeA != arraySizeB) {
        result = false;
    }

    if (!result) {
        std::string typeName =
            datatypeA == TYPE_STRUCT ? datatypeNameA : GetDatatypeName(datatypeA);
        if (arraySizeA > 0) {
            typeName += "[";
            typeName += std::to_string(arraySizeA);
            typeName += "]";
        }

        std::string typeName2 =
            datatypeB == TYPE_STRUCT ? datatypeNameB : GetDatatypeName(datatypeB);
        if (arraySizeB > 0) {
            typeName2 += "[";
            typeName2 += std::to_string(arraySizeB);
            typeName2 += "]";
        }

        SetError(std::format("Invalid assignment of '{}' to '{}'.", typeName2, typeName));
    }
    return result;
}

bool ShaderLanguage::CompareDatatypesInNodes(Node *a, Node *b) {
    return CompareDatatypes(a->GetDatatype(), a->GetDatatypeName(), a->GetArraySize(),
                            b->GetDatatype(), b->GetDatatypeName(), b->GetArraySize());
}

bool ShaderLanguage::ParseFunctionArguments(BlockNode *block, const FunctionInfo &functionInfo,
                                            OperatorNode *func, int *outCompleteArg) {
    TkPos pos = GetTkpos();
    Token tk = GetToken();

    if (tk.type == TK_PARENTHESIS_CLOSE) {
        return true;
    }

    SetTkpos(pos);

    while (true) {
        if (outCompleteArg) {
            pos = GetTkpos();
            tk = GetToken();

            if (tk.type == TK_CURSOR) {
                *outCompleteArg = std::ssize(func->arguments) - 1;
            } else {
                SetTkpos(pos);
            }
        }

        Node *arg = ParseAndReduceExpression(block, functionInfo);

        if (!arg) {
            return false;
        }

        if (m_IsConstDecl && arg->type == Node::NODE_TYPE_VARIABLE) {
            const VariableNode *var = static_cast<const VariableNode *>(arg);
            if (!var->isConst) {
                SetError("Expected constant expression.");
                return false;
            }
        }

        func->arguments.push_back(arg);

        tk = GetToken();

        if (tk.type == TK_PARENTHESIS_CLOSE) {
            return true;
        } else if (tk.type != TK_COMMA) {
            // something is broken
            SetError("Expected ',' or ')' after argument.");
            return false;
        }
    }

    return true;
}

bool ShaderLanguage::IsTokenOperator(TokenType type) {
    return (type == TK_OP_EQUAL || type == TK_OP_NOT_EQUAL || type == TK_OP_LESS ||
            type == TK_OP_LESS_EQUAL || type == TK_OP_GREATER || type == TK_OP_GREATER_EQUAL ||
            type == TK_OP_AND || type == TK_OP_OR || type == TK_OP_NOT || type == TK_OP_ADD ||
            type == TK_OP_SUB || type == TK_OP_MUL || type == TK_OP_DIV || type == TK_OP_MOD ||
            type == TK_OP_SHIFT_LEFT || type == TK_OP_SHIFT_RIGHT || type == TK_OP_ASSIGN ||
            type == TK_OP_ASSIGN_ADD || type == TK_OP_ASSIGN_SUB || type == TK_OP_ASSIGN_MUL ||
            type == TK_OP_ASSIGN_DIV || type == TK_OP_ASSIGN_MOD ||
            type == TK_OP_ASSIGN_SHIFT_LEFT || type == TK_OP_ASSIGN_SHIFT_RIGHT ||
            type == TK_OP_ASSIGN_BIT_AND || type == TK_OP_ASSIGN_BIT_OR ||
            type == TK_OP_ASSIGN_BIT_XOR || type == TK_OP_BIT_AND || type == TK_OP_BIT_OR ||
            type == TK_OP_BIT_XOR || type == TK_OP_BIT_INVERT || type == TK_OP_INCREMENT ||
            type == TK_OP_DECREMENT || type == TK_QUESTION || type == TK_COLON);
}

bool ShaderLanguage::IsTokenOperatorAssign(TokenType type) {
    return (type == TK_OP_ASSIGN || type == TK_OP_ASSIGN_ADD || type == TK_OP_ASSIGN_SUB ||
            type == TK_OP_ASSIGN_MUL || type == TK_OP_ASSIGN_DIV || type == TK_OP_ASSIGN_MOD ||
            type == TK_OP_ASSIGN_SHIFT_LEFT || type == TK_OP_ASSIGN_SHIFT_RIGHT ||
            type == TK_OP_ASSIGN_BIT_AND || type == TK_OP_ASSIGN_BIT_OR ||
            type == TK_OP_ASSIGN_BIT_XOR);
}

bool ShaderLanguage::IsTokenHint(TokenType type) {
    return int(type) > int(TK_STENCIL_MODE) && int(type) < int(TK_SHADER_TYPE);
}

bool ShaderLanguage::ConvertOperator(const OperatorNode *op, DataType toType, Scalar *value, bool inConstructor) {
    if (op->values.empty()) {
        if (ConvertScalar(op->GetDatatype(), toType)) {
            return true;
        }
        if (inConstructor) {
            return ConvertBooleanScalar(op->GetDatatype(), toType);
        }
        return false;
    }
    if (op->GetDatatype() == toType) {
        if (value) {
            for (int i = 0; i < std::ssize(op->values); i++) {
                value[i] = op->values[i];
            }
        }
        return true;
    }
    if (ConvertScalar(op->GetDatatype(), toType, &op->values[0], value)) {
        return true;
    }
    if (inConstructor) {
        return ConvertBooleanScalar(op->GetDatatype(), toType, &op->values[0], value);
    }
    return false;
}

bool ShaderLanguage::ConvertConstant(const ConstantNode *constant, DataType toType, Scalar *value, bool inConstructor) {
    if (constant->values.empty()) {
        if (ConvertScalar(constant->GetDatatype(), toType)) {
            return true;
        }
        if (inConstructor) {
            return ConvertBooleanScalar(constant->GetDatatype(), toType);
        }
        return false;
    }
    if (constant->GetDatatype() == toType) {
        if (value) {
            for (int i = 0; i < std::ssize(constant->values); i++) {
                value[i] = constant->values[i];
            }
        }
        return true;
    }
    if (ConvertScalar(constant->GetDatatype(), toType, &constant->values[0], value)) {
        return true;
    }
    if (inConstructor) {
        return ConvertBooleanScalar(constant->GetDatatype(), toType, &constant->values[0], value);
    }
    return false;
}

bool ShaderLanguage::ConvertScalar(DataType fromType, DataType toType, const Scalar *scalar, Scalar *value) {
    if (fromType == TYPE_INT && toType == TYPE_FLOAT) {
        if (scalar && value) {
            value->real = scalar->sint;
        }
        return true;
    } else if (fromType == TYPE_UINT && toType == TYPE_FLOAT) {
        if (scalar && value) {
            value->real = scalar->uint;
        }
        return true;
    } else if (fromType == TYPE_INT && toType == TYPE_UINT) {
        if (scalar) {
            if (scalar->sint < 0) {
                return false;
            }
            if (value) {
                value->uint = scalar->sint;
            }
        }
        return true;
    } else if (fromType == TYPE_UINT && toType == TYPE_INT) {
        if (scalar) {
            if (scalar->uint > 0x7FFFFFFF) {
                return false;
            }
            if (value) {
                value->sint = scalar->uint;
            }
        }
        return true;
    } else {
        return false;
    }
}

bool ShaderLanguage::ConvertBooleanScalar(DataType fromType, DataType toType, const Scalar *scalar, Scalar *value) {
    if (fromType != TYPE_BOOL) {
        return false;
    }
    if (toType == TYPE_FLOAT) {
        if (scalar && value) {
            value->real = scalar->boolean ? 1.0f : 0.0f;
        }
        return true;
    } else if (toType == TYPE_UINT) {
        if (scalar && value) {
            value->uint = scalar->boolean ? 1U : 0U;
        }
        return true;
    } else if (toType == TYPE_INT) {
        if (scalar && value) {
            value->sint = scalar->boolean ? 1 : 0;
        }
        return true;
    }
    return false;
}

bool ShaderLanguage::IsScalarType(DataType type) {
    return type == TYPE_BOOL || type == TYPE_INT || type == TYPE_UINT || type == TYPE_FLOAT;
}

bool ShaderLanguage::IsFloatType(DataType type) {
    switch (type) {
    case TYPE_FLOAT:
    case TYPE_VEC2:
    case TYPE_VEC3:
    case TYPE_VEC4:
    case TYPE_MAT2:
    case TYPE_MAT3:
    case TYPE_MAT4:
    case TYPE_SAMPLER2D:
    case TYPE_SAMPLER2DARRAY:
    case TYPE_SAMPLER3D:
    case TYPE_SAMPLERCUBE:
    case TYPE_SAMPLERCUBEARRAY: {
        return true;
    }
    default: {
        return false;
    }
    }
}
bool ShaderLanguage::IsSamplerType(DataType type) { return type > TYPE_MAT4 && type < TYPE_STRUCT; }

bool ShaderLanguage::ShaderLanguage::IsHintColor(ShaderLanguage::ShaderNode::Uniform::Hint hint) {
    return hint == ShaderLanguage::ShaderNode::Uniform::HINT_SOURCE_COLOR ||
           hint == ShaderLanguage::ShaderNode::Uniform::HINT_COLOR_CONVERSION_DISABLED;
}

namespace {

// Godot reads a bvec constant's flags from its scalars as ints (p_value[i].sint), whose bytes past the bool the parser
// leaves unset; they are read as booleans here (P49).
std::int32_t BoolFlag(const ShaderLanguage::Scalar &scalar, int bit) { return std::int32_t(scalar.boolean) << bit; }

} // namespace

ShaderValue ShaderLanguage::ConstantValueToVariant(const std::vector<Scalar> &value, DataType type, int inArraySize,
                                                   ShaderNode::Uniform::Hint hint) {
    int arraySize = inArraySize;

    if (value.size() > 0) {
        ShaderValue result;
        switch (type) {
        case ShaderLanguage::TYPE_BOOL:
            if (arraySize > 0) {
                std::vector<std::int32_t> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(value[i].boolean);
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(value[0].boolean);
            }
            break;
        case ShaderLanguage::TYPE_BVEC2:
            arraySize *= 2;

            if (arraySize > 0) {
                std::vector<std::int32_t> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(value[i].boolean);
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(BoolFlag(value[0], 0) | BoolFlag(value[1], 1));
            }
            break;
        case ShaderLanguage::TYPE_BVEC3:
            arraySize *= 3;

            if (arraySize > 0) {
                std::vector<std::int32_t> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(value[i].boolean);
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(BoolFlag(value[0], 0) | BoolFlag(value[1], 1) | BoolFlag(value[2], 2));
            }
            break;
        case ShaderLanguage::TYPE_BVEC4:
            arraySize *= 4;

            if (arraySize > 0) {
                std::vector<std::int32_t> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(value[i].boolean);
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(BoolFlag(value[0], 0) | BoolFlag(value[1], 1) | BoolFlag(value[2], 2) |
                                     BoolFlag(value[3], 3));
            }
            break;
        case ShaderLanguage::TYPE_INT:
            if (arraySize > 0) {
                std::vector<std::int32_t> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(value[i].sint);
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(value[0].sint);
            }
            break;
        case ShaderLanguage::TYPE_IVEC2:
            if (arraySize > 0) {
                arraySize *= 2;

                std::vector<std::int32_t> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(value[i].sint);
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(Math::IVec2(value[0].sint, value[1].sint));
            }
            break;
        case ShaderLanguage::TYPE_IVEC3:
            if (arraySize > 0) {
                arraySize *= 3;

                std::vector<std::int32_t> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(value[i].sint);
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(Math::IVec3(value[0].sint, value[1].sint, value[2].sint));
            }
            break;
        case ShaderLanguage::TYPE_IVEC4:
            if (arraySize > 0) {
                arraySize *= 4;

                std::vector<std::int32_t> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(value[i].sint);
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(Math::IVec4(value[0].sint, value[1].sint, value[2].sint, value[3].sint));
            }
            break;
        case ShaderLanguage::TYPE_UINT:
            if (arraySize > 0) {
                std::vector<std::int32_t> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(std::int32_t(value[i].uint));
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(value[0].uint);
            }
            break;
        case ShaderLanguage::TYPE_UVEC2:
            if (arraySize > 0) {
                arraySize *= 2;

                std::vector<std::int32_t> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(std::int32_t(value[i].uint));
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(Math::IVec2(std::int32_t(value[0].uint), std::int32_t(value[1].uint)));
            }
            break;
        case ShaderLanguage::TYPE_UVEC3:
            if (arraySize > 0) {
                arraySize *= 3;

                std::vector<std::int32_t> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(std::int32_t(value[i].uint));
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(
                    Math::IVec3(std::int32_t(value[0].uint), std::int32_t(value[1].uint), std::int32_t(value[2].uint)));
            }
            break;
        case ShaderLanguage::TYPE_UVEC4:
            if (arraySize > 0) {
                arraySize *= 4;

                std::vector<std::int32_t> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(std::int32_t(value[i].uint));
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(Math::IVec4(std::int32_t(value[0].uint), std::int32_t(value[1].uint),
                                                 std::int32_t(value[2].uint), std::int32_t(value[3].uint)));
            }
            break;
        case ShaderLanguage::TYPE_FLOAT:
            if (arraySize > 0) {
                std::vector<float> array;
                for (int i = 0; i < arraySize; i++) {
                    array.push_back(value[i].real);
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(value[0].real);
            }
            break;
        case ShaderLanguage::TYPE_VEC2:
            if (arraySize > 0) {
                arraySize *= 2;

                std::vector<Math::Vec2> array;
                for (int i = 0; i < arraySize; i += 2) {
                    array.push_back(Math::Vec2(value[i].real, value[i + 1].real));
                }
                result = ShaderValue(array);
            } else {
                result = ShaderValue(Math::Vec2(value[0].real, value[1].real));
            }
            break;
        case ShaderLanguage::TYPE_VEC3:
            if (arraySize > 0) {
                arraySize *= 3;

                if (ShaderLanguage::IsHintColor(hint)) {
                    std::vector<Color> array;
                    for (int i = 0; i < arraySize; i += 3) {
                        array.push_back(Color(value[i].real, value[i + 1].real, value[i + 2].real));
                    }
                    result = ShaderValue(array);
                } else {
                    std::vector<Math::Vec3> array;
                    for (int i = 0; i < arraySize; i += 3) {
                        array.push_back(Math::Vec3(value[i].real, value[i + 1].real, value[i + 2].real));
                    }
                    result = ShaderValue(array);
                }
            } else {
                if (ShaderLanguage::IsHintColor(hint)) {
                    result = ShaderValue(Color(value[0].real, value[1].real, value[2].real));
                } else {
                    result = ShaderValue(Math::Vec3(value[0].real, value[1].real, value[2].real));
                }
            }
            break;
        case ShaderLanguage::TYPE_VEC4:
            if (arraySize > 0) {
                arraySize *= 4;

                if (ShaderLanguage::IsHintColor(hint)) {
                    std::vector<Color> array;
                    for (int i = 0; i < arraySize; i += 4) {
                        array.push_back(Color(value[i].real, value[i + 1].real, value[i + 2].real, value[i + 3].real));
                    }
                    result = ShaderValue(array);
                } else {
                    std::vector<Math::Vec4> array;
                    for (int i = 0; i < arraySize; i += 4) {
                        array.push_back(
                            Math::Vec4(value[i].real, value[i + 1].real, value[i + 2].real, value[i + 3].real));
                    }
                    result = ShaderValue(array);
                }
            } else {
                if (ShaderLanguage::IsHintColor(hint)) {
                    result = ShaderValue(Color(value[0].real, value[1].real, value[2].real, value[3].real));
                } else {
                    result = ShaderValue(Math::Vec4(value[0].real, value[1].real, value[2].real, value[3].real));
                }
            }
            break;
        case ShaderLanguage::TYPE_MAT2:
            if (arraySize > 0) {
                arraySize *= 4;

                std::vector<float> array;
                for (int i = 0; i < arraySize; i += 4) {
                    array.push_back(value[i].real);
                    array.push_back(value[i + 1].real);
                    array.push_back(value[i + 2].real);
                    array.push_back(value[i + 3].real);
                }
                result = ShaderValue(array);
            } else {
                // Godot's Transform2D(x.x, x.y, y.x, y.y, origin): the matrix's columns become its rows (P50).
                result = ShaderValue(
                    ShaderValue::Transform2D(value[0].real, value[2].real, value[1].real, value[3].real, 0.0f, 0.0f));
            }
            break;
        case ShaderLanguage::TYPE_MAT3: {
            if (arraySize > 0) {
                arraySize *= 9;

                std::vector<float> array;
                for (int i = 0; i < arraySize; i += 9) {
                    for (int j = 0; j < 9; j++) {
                        array.push_back(value[i + j].real);
                    }
                }
                result = ShaderValue(array);
            } else {
                // Godot's Basis rows take the matrix's columns (P50).
                Math::Basis p;
                p.rows[0][0] = value[0].real;
                p.rows[0][1] = value[1].real;
                p.rows[0][2] = value[2].real;
                p.rows[1][0] = value[3].real;
                p.rows[1][1] = value[4].real;
                p.rows[1][2] = value[5].real;
                p.rows[2][0] = value[6].real;
                p.rows[2][1] = value[7].real;
                p.rows[2][2] = value[8].real;
                result = ShaderValue(p);
            }
            break;
        }
        case ShaderLanguage::TYPE_MAT4: {
            if (arraySize > 0) {
                arraySize *= 16;

                std::vector<float> array;
                for (int i = 0; i < arraySize; i += 16) {
                    for (int j = 0; j < 16; j++) {
                        array.push_back(value[i + j].real);
                    }
                }
                result = ShaderValue(array);
            } else {
                // Godot's Projection of four columns.
                const Math::Mat4 p(Math::Vec4(value[0].real, value[1].real, value[2].real, value[3].real),
                                   Math::Vec4(value[4].real, value[5].real, value[6].real, value[7].real),
                                   Math::Vec4(value[8].real, value[9].real, value[10].real, value[11].real),
                                   Math::Vec4(value[12].real, value[13].real, value[14].real, value[15].real));
                result = ShaderValue(p);
            }
            break;
        }
        case ShaderLanguage::TYPE_ISAMPLER2DARRAY:
        case ShaderLanguage::TYPE_ISAMPLER2D:
        case ShaderLanguage::TYPE_ISAMPLER3D:
        case ShaderLanguage::TYPE_SAMPLER2DARRAY:
        case ShaderLanguage::TYPE_SAMPLER2D:
        case ShaderLanguage::TYPE_SAMPLER3D:
        case ShaderLanguage::TYPE_USAMPLER2DARRAY:
        case ShaderLanguage::TYPE_USAMPLER2D:
        case ShaderLanguage::TYPE_USAMPLER3D:
        case ShaderLanguage::TYPE_SAMPLERCUBE:
        case ShaderLanguage::TYPE_SAMPLERCUBEARRAY:
        case ShaderLanguage::TYPE_SAMPLEREXT: {
            // Texture types, likely not relevant here.
            break;
        }
        case ShaderLanguage::TYPE_STRUCT:
            break;
        case ShaderLanguage::TYPE_VOID:
            break;
        case ShaderLanguage::TYPE_MAX:
            break;
        }
        return result;
    }
    return ShaderValue();
}

ShaderValue ShaderLanguage::GetDefaultDatatypeValue(DataType type, int inArraySize, ShaderNode::Uniform::Hint hint) {
    int arraySize = inArraySize;

    // Godot's VariantInitializer and VariantDefaultInitializer: each type's default.
    ShaderValue result;
    switch (type) {
    case ShaderLanguage::TYPE_BOOL:
        if (arraySize > 0) {
            result = ShaderValue(std::vector<std::int32_t>(arraySize, false));
        } else {
            result = ShaderValue::Construct(ShaderValue::BOOL);
        }
        break;
    case ShaderLanguage::TYPE_BVEC2:
        arraySize *= 2;

        if (arraySize > 0) {
            result = ShaderValue(std::vector<std::int32_t>(arraySize, false));
        } else {
            result = ShaderValue::Construct(ShaderValue::INT);
        }
        break;
    case ShaderLanguage::TYPE_BVEC3:
        arraySize *= 3;

        if (arraySize > 0) {
            result = ShaderValue(std::vector<std::int32_t>(arraySize, false));
        } else {
            result = ShaderValue::Construct(ShaderValue::INT);
        }
        break;
    case ShaderLanguage::TYPE_BVEC4:
        arraySize *= 4;

        if (arraySize > 0) {
            result = ShaderValue(std::vector<std::int32_t>(arraySize, false));
        } else {
            result = ShaderValue::Construct(ShaderValue::INT);
        }
        break;
    case ShaderLanguage::TYPE_INT:
        if (arraySize > 0) {
            result = ShaderValue(std::vector<std::int32_t>(arraySize, 0));
        } else {
            result = ShaderValue::Construct(ShaderValue::INT);
        }
        break;
    case ShaderLanguage::TYPE_IVEC2:
        if (arraySize > 0) {
            arraySize *= 2;

            result = ShaderValue(std::vector<std::int32_t>(arraySize, 0));
        } else {
            result = ShaderValue::Construct(ShaderValue::VECTOR2I);
        }
        break;
    case ShaderLanguage::TYPE_IVEC3:
        if (arraySize > 0) {
            arraySize *= 3;

            result = ShaderValue(std::vector<std::int32_t>(arraySize, 0));
        } else {
            result = ShaderValue::Construct(ShaderValue::VECTOR3I);
        }
        break;
    case ShaderLanguage::TYPE_IVEC4:
        if (arraySize > 0) {
            arraySize *= 4;

            result = ShaderValue(std::vector<std::int32_t>(arraySize, 0));
        } else {
            result = ShaderValue::Construct(ShaderValue::VECTOR4I);
        }
        break;
    case ShaderLanguage::TYPE_UINT:
        if (arraySize > 0) {
            result = ShaderValue(std::vector<std::int32_t>(arraySize, 0U));
        } else {
            result = ShaderValue::Construct(ShaderValue::INT);
        }
        break;
    case ShaderLanguage::TYPE_UVEC2:
        if (arraySize > 0) {
            arraySize *= 2;

            result = ShaderValue(std::vector<std::int32_t>(arraySize, 0U));
        } else {
            result = ShaderValue::Construct(ShaderValue::VECTOR2I);
        }
        break;
    case ShaderLanguage::TYPE_UVEC3:
        if (arraySize > 0) {
            arraySize *= 3;

            result = ShaderValue(std::vector<std::int32_t>(arraySize, 0U));
        } else {
            result = ShaderValue::Construct(ShaderValue::VECTOR3I);
        }
        break;
    case ShaderLanguage::TYPE_UVEC4:
        if (arraySize > 0) {
            arraySize *= 4;

            result = ShaderValue(std::vector<std::int32_t>(arraySize, 0U));
        } else {
            result = ShaderValue::Construct(ShaderValue::VECTOR4I);
        }
        break;
    case ShaderLanguage::TYPE_FLOAT:
        if (arraySize > 0) {
            result = ShaderValue(std::vector<float>(arraySize, 0.0f));
        } else {
            result = ShaderValue::Construct(ShaderValue::FLOAT);
        }
        break;
    case ShaderLanguage::TYPE_VEC2:
        if (arraySize > 0) {
            result = ShaderValue(std::vector<Math::Vec2>(arraySize, Math::Vec2(0.0f, 0.0f)));
        } else {
            result = ShaderValue::Construct(ShaderValue::VECTOR2);
        }
        break;
    case ShaderLanguage::TYPE_VEC3:
        if (arraySize > 0) {
            if (hint == ShaderLanguage::ShaderNode::Uniform::HINT_SOURCE_COLOR) {
                result = ShaderValue(std::vector<Color>(arraySize, Color(0.0f, 0.0f, 0.0f)));
            } else {
                result = ShaderValue(std::vector<Math::Vec3>(arraySize, Math::Vec3(0.0f, 0.0f, 0.0f)));
            }
        } else {
            if (hint == ShaderLanguage::ShaderNode::Uniform::HINT_SOURCE_COLOR) {
                result = ShaderValue::Construct(ShaderValue::COLOR);
            } else {
                result = ShaderValue::Construct(ShaderValue::VECTOR3);
            }
        }
        break;
    case ShaderLanguage::TYPE_VEC4:
        if (arraySize > 0) {
            if (hint == ShaderLanguage::ShaderNode::Uniform::HINT_SOURCE_COLOR) {
                result = ShaderValue(std::vector<Color>(arraySize, Color(0.0f, 0.0f, 0.0f, 0.0f)));
            } else {
                result = ShaderValue(std::vector<Math::Vec4>(arraySize, Math::Vec4(0.0f, 0.0f, 0.0f, 0.0f)));
            }
        } else {
            if (hint == ShaderLanguage::ShaderNode::Uniform::HINT_SOURCE_COLOR) {
                result = ShaderValue::Construct(ShaderValue::COLOR);
            } else {
                result = ShaderValue::Construct(ShaderValue::VECTOR4);
            }
        }
        break;
    case ShaderLanguage::TYPE_MAT2:
        if (arraySize > 0) {
            result = ShaderValue(std::vector<float>(std::size_t(arraySize) * 4, 0.0f));
        } else {
            result = ShaderValue::Construct(ShaderValue::TRANSFORM2D);
        }
        break;
    case ShaderLanguage::TYPE_MAT3: {
        if (arraySize > 0) {
            result = ShaderValue(std::vector<float>(std::size_t(arraySize) * 9, 0.0f));
        } else {
            result = ShaderValue::Construct(ShaderValue::BASIS);
        }
        break;
    }
    case ShaderLanguage::TYPE_MAT4: {
        if (arraySize > 0) {
            result = ShaderValue(std::vector<float>(std::size_t(arraySize) * 16, 0.0f));
        } else {
            result = ShaderValue::Construct(ShaderValue::PROJECTION);
        }
        break;
    }
    default: {
    } break;
    }
    return result;
}

namespace {

// uniform_to_property_info's hint strings.
constexpr std::string_view kHintFlagOn = "On"; // RTR("On"): the editor translates it
constexpr std::string_view kHintFlagsXy = "x,y";
constexpr std::string_view kHintFlagsXyz = "x,y,z";
constexpr std::string_view kHintFlagsXyzw = "x,y,z,w";
constexpr std::string_view kHintEnumSeparator = ",";
constexpr std::string_view kTexture2DType = "Texture2D";
constexpr std::string_view kTextureLayeredType = "TextureLayered";
constexpr std::string_view kTexture3DType = "Texture3D";
constexpr std::string_view kExternalTextureType = "ExternalTexture";
constexpr std::uint32_t kUintRangeMin = 0;

// "<element type>/<element hint>:<hint string>", Godot's typed-array hint.
std::string TypeHintString(ShaderValue::Type type, PropertyHint hint, std::string_view hintString) {
    return std::format("{}/{}:{}", int(type), int(hint), hintString);
}

// Godot's MAKE_RESOURCE_TYPE_HINT.
std::string MakeResourceTypeHint(std::string_view type) {
    return TypeHintString(ShaderValue::OBJECT, PROPERTY_HINT_RESOURCE_TYPE, type);
}

std::string RangeHintString(const float (&range)[3]) {
    return Rtos(range[0]) + "," + Rtos(range[1]) + "," + Rtos(range[2]);
}

std::string JoinEnumNames(const std::vector<std::string> &names) {
    std::string joined;
    for (std::size_t i = 0; i < names.size(); i++) {
        if (i > 0) {
            joined += kHintEnumSeparator;
        }
        joined += names[i];
    }
    return joined;
}

} // namespace

PropertyInfo ShaderLanguage::UniformToPropertyInfo(const ShaderNode::Uniform &uniform) {
    PropertyInfo pi;
    switch (uniform.type) {
    case ShaderLanguage::TYPE_VOID:
        pi.type = ShaderValue::NIL;
        break;
    case ShaderLanguage::TYPE_BOOL:
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_INT32_ARRAY;
            pi.hint = PROPERTY_HINT_TYPE_STRING;
            pi.hintString = TypeHintString(ShaderValue::INT, PROPERTY_HINT_FLAGS, kHintFlagOn);
        } else {
            pi.type = ShaderValue::BOOL;
        }
        break;
    case ShaderLanguage::TYPE_BVEC2:
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_INT32_ARRAY;
            pi.hint = PROPERTY_HINT_TYPE_STRING;
            pi.hintString = TypeHintString(ShaderValue::INT, PROPERTY_HINT_FLAGS, kHintFlagsXy);
        } else {
            pi.type = ShaderValue::INT;
            pi.hint = PROPERTY_HINT_FLAGS;
            pi.hintString = kHintFlagsXy;
        }
        break;
    case ShaderLanguage::TYPE_BVEC3:
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_INT32_ARRAY;
            pi.hint = PROPERTY_HINT_TYPE_STRING;
            pi.hintString = TypeHintString(ShaderValue::INT, PROPERTY_HINT_FLAGS, kHintFlagsXyz);
        } else {
            pi.type = ShaderValue::INT;
            pi.hint = PROPERTY_HINT_FLAGS;
            pi.hintString = kHintFlagsXyz;
        }
        break;
    case ShaderLanguage::TYPE_BVEC4:
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_INT32_ARRAY;
            pi.hint = PROPERTY_HINT_TYPE_STRING;
            pi.hintString = TypeHintString(ShaderValue::INT, PROPERTY_HINT_FLAGS, kHintFlagsXyzw);
        } else {
            pi.type = ShaderValue::INT;
            pi.hint = PROPERTY_HINT_FLAGS;
            pi.hintString = kHintFlagsXyzw;
        }
        break;
    case ShaderLanguage::TYPE_UINT:
    case ShaderLanguage::TYPE_INT: {
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_INT32_ARRAY;
            // TODO: Handle range and encoding for for unsigned values.
        } else if (uniform.hint == ShaderLanguage::ShaderNode::Uniform::HINT_ENUM) {
            pi.type = ShaderValue::INT;
            pi.hint = PROPERTY_HINT_ENUM;
            pi.hintString = JoinEnumNames(uniform.hintEnumNames);
        } else {
            pi.type = ShaderValue::INT;
            pi.hint = PROPERTY_HINT_RANGE;
            if (uniform.hint == ShaderLanguage::ShaderNode::Uniform::HINT_RANGE) {
                pi.hintString = RangeHintString(uniform.hintRange);
            } else if (uniform.type == ShaderLanguage::TYPE_UINT) {
                pi.hintString = std::format("{},{}", kUintRangeMin, std::numeric_limits<std::uint32_t>::max());
            } else {
                pi.hintString = std::format("{},{}", std::numeric_limits<std::int32_t>::min(),
                                            std::numeric_limits<std::int32_t>::max());
            }
        }
    } break;
    case ShaderLanguage::TYPE_UVEC2:
    case ShaderLanguage::TYPE_IVEC2: {
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_INT32_ARRAY;
            // TODO: Handle vector pairs?
        } else {
            pi.type = ShaderValue::VECTOR2I;
        }
    } break;
    case ShaderLanguage::TYPE_UVEC3:
    case ShaderLanguage::TYPE_IVEC3: {
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_INT32_ARRAY;
            // TODO: Handle vector pairs?
        } else {
            pi.type = ShaderValue::VECTOR3I;
        }
    } break;
    case ShaderLanguage::TYPE_UVEC4:
    case ShaderLanguage::TYPE_IVEC4: {
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_INT32_ARRAY;
            // TODO: Handle vector pairs?
        } else {
            pi.type = ShaderValue::VECTOR4I;
        }
    } break;
    case ShaderLanguage::TYPE_FLOAT: {
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_FLOAT32_ARRAY;
        } else {
            pi.type = ShaderValue::FLOAT;
            if (uniform.hint == ShaderLanguage::ShaderNode::Uniform::HINT_RANGE) {
                pi.hint = PROPERTY_HINT_RANGE;
                pi.hintString = RangeHintString(uniform.hintRange);
            }
        }
    } break;
    case ShaderLanguage::TYPE_VEC2:
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_VECTOR2_ARRAY;
        } else {
            pi.type = ShaderValue::VECTOR2;
        }
        break;
    case ShaderLanguage::TYPE_VEC3:
        if (uniform.arraySize > 0) {
            if (ShaderLanguage::IsHintColor(uniform.hint)) {
                pi.hint = PROPERTY_HINT_COLOR_NO_ALPHA;
                pi.type = ShaderValue::PACKED_COLOR_ARRAY;
            } else {
                pi.type = ShaderValue::PACKED_VECTOR3_ARRAY;
            }
        } else {
            if (ShaderLanguage::IsHintColor(uniform.hint)) {
                pi.hint = PROPERTY_HINT_COLOR_NO_ALPHA;
                pi.type = ShaderValue::COLOR;
            } else {
                pi.type = ShaderValue::VECTOR3;
            }
        }
        break;
    case ShaderLanguage::TYPE_VEC4: {
        if (uniform.arraySize > 0) {
            if (ShaderLanguage::IsHintColor(uniform.hint)) {
                pi.type = ShaderValue::PACKED_COLOR_ARRAY;
            } else {
                pi.type = ShaderValue::PACKED_VECTOR4_ARRAY;
            }
        } else {
            if (ShaderLanguage::IsHintColor(uniform.hint)) {
                pi.type = ShaderValue::COLOR;
            } else {
                pi.type = ShaderValue::VECTOR4;
            }
        }
    } break;
    case ShaderLanguage::TYPE_MAT2:
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_FLOAT32_ARRAY;
        } else {
            pi.type = ShaderValue::TRANSFORM2D;
        }
        break;
    case ShaderLanguage::TYPE_MAT3:
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_FLOAT32_ARRAY;
        } else {
            pi.type = ShaderValue::BASIS;
        }
        break;
    case ShaderLanguage::TYPE_MAT4:
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::PACKED_FLOAT32_ARRAY;
        } else {
            pi.type = ShaderValue::PROJECTION;
        }
        break;
    case ShaderLanguage::TYPE_SAMPLER2D:
    case ShaderLanguage::TYPE_ISAMPLER2D:
    case ShaderLanguage::TYPE_USAMPLER2D: {
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::ARRAY;
            pi.hint = PROPERTY_HINT_ARRAY_TYPE;
            pi.hintString = MakeResourceTypeHint(kTexture2DType);
        } else {
            pi.type = ShaderValue::OBJECT;
            pi.hint = PROPERTY_HINT_RESOURCE_TYPE;
            pi.hintString = kTexture2DType;
        }
    } break;
    case ShaderLanguage::TYPE_SAMPLER2DARRAY:
    case ShaderLanguage::TYPE_ISAMPLER2DARRAY:
    case ShaderLanguage::TYPE_USAMPLER2DARRAY:
    case ShaderLanguage::TYPE_SAMPLERCUBE:
    case ShaderLanguage::TYPE_SAMPLERCUBEARRAY: {
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::ARRAY;
            pi.hint = PROPERTY_HINT_ARRAY_TYPE;
            pi.hintString = MakeResourceTypeHint(kTextureLayeredType);
        } else {
            pi.type = ShaderValue::OBJECT;
            pi.hint = PROPERTY_HINT_RESOURCE_TYPE;
            pi.hintString = kTextureLayeredType;
        }
    } break;
    case ShaderLanguage::TYPE_SAMPLER3D:
    case ShaderLanguage::TYPE_ISAMPLER3D:
    case ShaderLanguage::TYPE_USAMPLER3D: {
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::ARRAY;
            pi.hint = PROPERTY_HINT_ARRAY_TYPE;
            pi.hintString = MakeResourceTypeHint(kTexture3DType);
        } else {
            pi.type = ShaderValue::OBJECT;
            pi.hint = PROPERTY_HINT_RESOURCE_TYPE;
            pi.hintString = kTexture3DType;
        }
    } break;
    case ShaderLanguage::TYPE_SAMPLEREXT: {
        if (uniform.arraySize > 0) {
            pi.type = ShaderValue::ARRAY;
            pi.hint = PROPERTY_HINT_ARRAY_TYPE;
            pi.hintString = MakeResourceTypeHint(kExternalTextureType);
        } else {
            pi.type = ShaderValue::OBJECT;
            pi.hint = PROPERTY_HINT_RESOURCE_TYPE;
            pi.hintString = kExternalTextureType;
        }
    } break;
    case ShaderLanguage::TYPE_STRUCT: {
        // FIXME: Implement this.
    } break;
    case ShaderLanguage::TYPE_MAX:
        break;
    }
    pi.usage = uniform.propertyUsage;
    return pi;
}

std::uint32_t ShaderLanguage::GetDatatypeSize(ShaderLanguage::DataType type) {
    switch (type) {
    case TYPE_VOID:
        return 0;
    case TYPE_BOOL:
        return 4;
    case TYPE_BVEC2:
        return 8;
    case TYPE_BVEC3:
        return 12;
    case TYPE_BVEC4:
        return 16;
    case TYPE_INT:
        return 4;
    case TYPE_IVEC2:
        return 8;
    case TYPE_IVEC3:
        return 12;
    case TYPE_IVEC4:
        return 16;
    case TYPE_UINT:
        return 4;
    case TYPE_UVEC2:
        return 8;
    case TYPE_UVEC3:
        return 12;
    case TYPE_UVEC4:
        return 16;
    case TYPE_FLOAT:
        return 4;
    case TYPE_VEC2:
        return 8;
    case TYPE_VEC3:
        return 12;
    case TYPE_VEC4:
        return 16;
    case TYPE_MAT2:
        return 32; // 4 * 4 + 4 * 4
    case TYPE_MAT3:
        return 48; // 4 * 4 + 4 * 4 + 4 * 4
    case TYPE_MAT4:
        return 64;
    case TYPE_SAMPLER2D:
        return 16;
    case TYPE_ISAMPLER2D:
        return 16;
    case TYPE_USAMPLER2D:
        return 16;
    case TYPE_SAMPLER2DARRAY:
        return 16;
    case TYPE_ISAMPLER2DARRAY:
        return 16;
    case TYPE_USAMPLER2DARRAY:
        return 16;
    case TYPE_SAMPLER3D:
        return 16;
    case TYPE_ISAMPLER3D:
        return 16;
    case TYPE_USAMPLER3D:
        return 16;
    case TYPE_SAMPLERCUBE:
        return 16;
    case TYPE_SAMPLERCUBEARRAY:
        return 16;
    case TYPE_SAMPLEREXT:
        return 16;
    case TYPE_STRUCT:
        return 0;
    case TYPE_MAX: {
        RUNIC_SHADER_FAIL_V(0);
    };
    }
    RUNIC_SHADER_FAIL_V(0);
}

std::uint32_t ShaderLanguage::GetDatatypeComponentCount(ShaderLanguage::DataType type) {
    switch (type) {
    case TYPE_BOOL:
        return 1U;
    case TYPE_BVEC2:
        return 2U;
    case TYPE_BVEC3:
        return 3U;
    case TYPE_BVEC4:
        return 4U;
    case TYPE_INT:
        return 1U;
    case TYPE_IVEC2:
        return 2U;
    case TYPE_IVEC3:
        return 3U;
    case TYPE_IVEC4:
        return 4U;
    case TYPE_UINT:
        return 1U;
    case TYPE_UVEC2:
        return 2U;
    case TYPE_UVEC3:
        return 3U;
    case TYPE_UVEC4:
        return 4U;
    case TYPE_FLOAT:
        return 1U;
    case TYPE_VEC2:
        return 2U;
    case TYPE_VEC3:
        return 3U;
    case TYPE_VEC4:
        return 4U;
    case TYPE_MAT2:
        return 4U;
    case TYPE_MAT3:
        return 9U;
    case TYPE_MAT4:
        return 16U;
    default:
        break;
    }
    return 0U;
}

void ShaderLanguage::GetKeywordList(std::list<std::string> *outKeywords) {
    std::unordered_set<std::string> kws;

    int idx = 0;

    while (m_KeywordList[idx].text) {
        kws.insert(m_KeywordList[idx].text);
        idx++;
    }

    idx = 0;

    while (m_BuiltinFuncDefs[idx].name) {
        kws.insert(m_BuiltinFuncDefs[idx].name);

        idx++;
    }

    for (const std::string &E : kws) {
        outKeywords->push_back(E);
    }
}

bool ShaderLanguage::IsControlFlowKeyword(std::string keyword) {
    return keyword == "break" || keyword == "case" || keyword == "continue" ||
           keyword == "default" || keyword == "do" || keyword == "else" || keyword == "for" ||
           keyword == "if" || keyword == "return" || keyword == "switch" || keyword == "while";
}

void ShaderLanguage::GetBuiltinFuncs(std::list<std::string> *outKeywords) {
    std::unordered_set<std::string> kws;

    int idx = 0;

    while (m_BuiltinFuncDefs[idx].name) {
        kws.insert(m_BuiltinFuncDefs[idx].name);

        idx++;
    }

    for (const std::string &E : kws) {
        outKeywords->push_back(E);
    }
}

ShaderLanguage::DataType ShaderLanguage::GetScalarType(DataType type) {
    static const DataType scalarTypes[] = {
        TYPE_VOID,  TYPE_BOOL,  TYPE_BOOL,  TYPE_BOOL,  TYPE_BOOL,  TYPE_INT,   TYPE_INT,
        TYPE_INT,   TYPE_INT,   TYPE_UINT,  TYPE_UINT,  TYPE_UINT,  TYPE_UINT,  TYPE_FLOAT,
        TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT,
        TYPE_INT,   TYPE_UINT,  TYPE_FLOAT, TYPE_INT,   TYPE_UINT,  TYPE_FLOAT, TYPE_INT,
        TYPE_UINT,  TYPE_FLOAT, TYPE_FLOAT, TYPE_FLOAT, TYPE_VOID,
    };

    static_assert(std::size(scalarTypes) == TYPE_MAX);

    return scalarTypes[type];
}

int ShaderLanguage::GetCardinality(DataType type) {
    static const int cardinalityTable[] = {
        0, 1, 2,  3, 4, 1, 2, 3, 4, 1, 2, 3, 4, 1, 2, 3, 4,
        4, 9, 16, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    };

    static_assert(std::size(cardinalityTable) == TYPE_MAX);

    return cardinalityTable[type];
}

bool ShaderLanguage::GetCompletableIdentifier(BlockNode *block, CompletionType type,
                                              std::string &identifier) {
    identifier = std::string();

    TkPos pos = {0, 0};

    Token tk = GetToken();

    if (tk.type == TK_IDENTIFIER) {
        identifier = tk.text;
        pos = GetTkpos();
        tk = GetToken();
    }

    if (tk.type == TK_CURSOR) {
        m_CompletionType = type;
        m_CompletionLine = m_TkLine;
        m_CompletionBlock = block;

        pos = GetTkpos();
        tk = GetToken();

        if (tk.type == TK_IDENTIFIER) {
            identifier = identifier + tk.text;
        } else {
            SetTkpos(pos);
        }
        return true;
    } else if (identifier != std::string()) {
        SetTkpos(pos);
    }

    return false;
}

bool ShaderLanguage::IsOperatorAssign(Operator op) const {
    switch (op) {
    case OP_ASSIGN:
    case OP_ASSIGN_ADD:
    case OP_ASSIGN_SUB:
    case OP_ASSIGN_MUL:
    case OP_ASSIGN_DIV:
    case OP_ASSIGN_MOD:
    case OP_ASSIGN_SHIFT_LEFT:
    case OP_ASSIGN_SHIFT_RIGHT:
    case OP_ASSIGN_BIT_AND:
    case OP_ASSIGN_BIT_OR:
    case OP_ASSIGN_BIT_XOR:
        return true;
    default:
        return false;
    }
}

bool ShaderLanguage::ValidateVaryingAssign(ShaderNode::Varying &varying, std::string *outMessage) {
    if (m_CurrentFunction != "vertex" && m_CurrentFunction != "fragment") {
        *outMessage =
            std::format("Varying may not be assigned in the '{}' function.", m_CurrentFunction);
        return false;
    }
    switch (varying.stage) {
    case ShaderNode::Varying::STAGE_UNKNOWN: // first assign
        if (m_CurrentFunction == m_VaryingFunctionNames.vertex) {
            if (varying.type < TYPE_INT) {
                *outMessage = std::format(
                    "Varying with '{}' data type may only be assigned in the '{}' function.",
                    GetDatatypeName(varying.type), "fragment");
                return false;
            }
            varying.stage = ShaderNode::Varying::STAGE_VERTEX;
        } else if (m_CurrentFunction == m_VaryingFunctionNames.fragment) {
            varying.stage = ShaderNode::Varying::STAGE_FRAGMENT;
        }
        break;
    case ShaderNode::Varying::STAGE_VERTEX:
        if (m_CurrentFunction == m_VaryingFunctionNames.fragment) {
            *outMessage = std::format(
                "Varyings which assigned in '{}' function may not be reassigned in '{}' or '{}'.",
                "vertex", "fragment", "light");
            return false;
        }
        break;
    case ShaderNode::Varying::STAGE_FRAGMENT:
        if (m_CurrentFunction == m_VaryingFunctionNames.vertex) {
            *outMessage = std::format(
                "Varyings which assigned in '{}' function may not be reassigned in '{}' or '{}'.",
                "fragment", "vertex", "light");
            return false;
        }
        break;
    default:
        break;
    }
    return true;
}

bool ShaderLanguage::CheckNodeConstness(const Node *node) const {
    switch (node->type) {
    case Node::NODE_TYPE_OPERATOR: {
        const OperatorNode *opNode = static_cast<const OperatorNode *>(node);
        for (int i = int(opNode->op == OP_CALL); i < std::ssize(opNode->arguments); i++) {
            if (!CheckNodeConstness(opNode->arguments[i])) {
                return false;
            }
        }
    } break;
    case Node::NODE_TYPE_CONSTANT:
        break;
    case Node::NODE_TYPE_VARIABLE: {
        const VariableNode *varNode = static_cast<const VariableNode *>(node);
        if (!varNode->isConst) {
            return false;
        }
    } break;
    case Node::NODE_TYPE_ARRAY: {
        const ArrayNode *arrNode = static_cast<const ArrayNode *>(node);
        if (!arrNode->isConst) {
            return false;
        }
    } break;
    default:
        return false;
    }
    return true;
}

bool ShaderLanguage::CheckRestrictedFunc(const std::string &name,
                                         const std::string &currentFunction) const {
    int idx = 0;

    while (m_FragOnlyFuncDefs[idx].name) {
        if (std::string(m_FragOnlyFuncDefs[idx].name) == name) {
            if (m_IsSupportedFragOnlyFuncs) {
                if (currentFunction == "vertex" && m_Stages->contains(currentFunction)) {
                    return true;
                }
            } else {
                return true;
            }
            break;
        }
        idx++;
    }

    return false;
}

bool ShaderLanguage::ValidateRestrictedFunc(const std::string &name, const CallInfo *inFuncInfo,
                                            bool isBuiltinHint) {
    const bool isInRestrictedFunction = inFuncInfo->name == "vertex";

    // No need to check up the hierarchy if it's a built-in.
    if (!isBuiltinHint) {
        for (const CallInfo *funcInfo : inFuncInfo->calls) {
            if (isInRestrictedFunction && funcInfo->name != name) {
                // Skips check for non-called method.
                continue;
            }

            if (!ValidateRestrictedFunc(name, funcInfo)) {
                return false;
            }
        }
    }

    if (!inFuncInfo->usesRestrictedItems.empty()) {
        const std::pair<std::string, CallInfo::Item> &firstElement =
            inFuncInfo->usesRestrictedItems.front();

        if (firstElement.second.type == CallInfo::Item::ITEM_TYPE_VARYING) {
            const ShaderNode::Varying &varying = m_Shader->varyings[firstElement.first];

            if (varying.stage == ShaderNode::Varying::STAGE_VERTEX) {
                return true;
            }
        }

        SetTkpos(firstElement.second.pos);

        if (isInRestrictedFunction) {
            SetError(std::format("'{}' cannot be used within the '{}' processor function.",
                                 firstElement.first, "vertex"));
        } else {
            SetError(std::format("'{}' cannot be used here, because '{}' is called by the '{}' "
                                 "processor function (which is not allowed).",
                                 firstElement.first, inFuncInfo->name, "vertex"));
        }
        return false;
    }

    return true;
}

bool ShaderLanguage::ValidateAssign(Node *node, const FunctionInfo &functionInfo,
                                    std::string *outMessage) {
    if (node->type == Node::NODE_TYPE_OPERATOR) {
        OperatorNode *op = static_cast<OperatorNode *>(node);

        if (op->op == OP_INDEX) {
            return ValidateAssign(op->arguments[0], functionInfo, outMessage);

        } else if (IsOperatorAssign(op->op)) {
            // chained assignment
            return ValidateAssign(op->arguments[1], functionInfo, outMessage);

        } else if (op->op == OP_CALL) {
            if (outMessage) {
                *outMessage = "Assignment to function.";
            }
            return false;
        }

    } else if (node->type == Node::NODE_TYPE_MEMBER) {
        MemberNode *member = static_cast<MemberNode *>(node);

        if (member->hasSwizzlingDuplicates) {
            if (outMessage) {
                *outMessage = "Swizzling assignment contains duplicates.";
            }
            return false;
        }

        return ValidateAssign(member->owner, functionInfo, outMessage);

    } else if (node->type == Node::NODE_TYPE_VARIABLE) {
        VariableNode *var = static_cast<VariableNode *>(node);

        if (m_Shader->uniforms.contains(var->name)) {
            if (outMessage) {
                *outMessage = "Assignment to uniform.";
            }
            return false;
        }

        if (m_Shader->constants.contains(var->name) || var->isConst) {
            if (outMessage) {
                *outMessage = "Constants cannot be modified.";
            }
            return false;
        }

        if (m_Shader->varyings.contains(var->name)) {
            return ValidateVaryingAssign(m_Shader->varyings[var->name], outMessage);
        }

        if (!(functionInfo.builtIns.contains(var->name) &&
              functionInfo.builtIns.at(var->name).constant)) {
            return true;
        }
    } else if (node->type == Node::NODE_TYPE_ARRAY) {
        ArrayNode *arr = static_cast<ArrayNode *>(node);

        if (m_Shader->constants.contains(arr->name) || arr->isConst) {
            if (outMessage) {
                *outMessage = "Constants cannot be modified.";
            }
            return false;
        }

        return true;
    }

    if (outMessage) {
        *outMessage = "Assignment to constant expression.";
    }
    return false;
}

ShaderLanguage::ShaderNode::Uniform::Hint
ShaderLanguage::SanitizeHint(ShaderNode::Uniform::Hint hint) {
    if (hint == ShaderNode::Uniform::HINT_SCREEN_TEXTURE ||
        hint == ShaderNode::Uniform::HINT_NORMAL_ROUGHNESS_TEXTURE ||
        hint == ShaderNode::Uniform::HINT_DEPTH_TEXTURE) {
        return hint;
    }
    return ShaderNode::Uniform::HINT_NONE;
}

bool ShaderLanguage::PropagateFunctionCallSamplerUniformSettings(const std::string &name,
                                                                 int argument, TextureFilter filter,
                                                                 TextureRepeat repeat,
                                                                 ShaderNode::Uniform::Hint hint) {
    for (int i = 0; i < std::ssize(m_Shader->vfunctions); i++) {
        if (m_Shader->vfunctions[i].name == name) {
            RUNIC_SHADER_FAIL_INDEX_V(argument, std::ssize(m_Shader->vfunctions[i].function->arguments),
                                      false);
            FunctionNode::Argument *arg = &m_Shader->vfunctions[i].function->arguments[argument];
            if (arg->texBuiltinCheck) {
                SetError(std::format("Sampler argument {} of function '{}' called more than once "
                                     "using both built-ins and uniform textures, this is not "
                                     "supported (use either one or the other).",
                                     argument, std::string(name)));
                return false;
            } else if (arg->texArgumentCheck) {
                // Was checked, verify that filter, repeat, and hint are the same.
                if (arg->texArgumentFilter == filter && arg->texArgumentRepeat == repeat &&
                    arg->texHint == SanitizeHint(hint)) {
                    return true;
                } else {
                    SetError(std::format(
                        "Sampler argument {} of function '{}' called more than once using "
                        "textures that differ in either filter, repeat, or texture hint setting.",
                        argument, std::string(name)));
                    return false;
                }
            } else {
                arg->texArgumentCheck = true;
                arg->texArgumentFilter = filter;
                arg->texArgumentRepeat = repeat;
                arg->texHint = SanitizeHint(hint);
                for (auto &E : arg->texArgumentConnect) {
                    for (const int &F : E.second) {
                        if (!PropagateFunctionCallSamplerUniformSettings(E.first, F, filter, repeat,
                                                                         hint)) {
                            return false;
                        }
                    }
                }
                return true;
            }
        }
    }
    RUNIC_SHADER_FAIL_V(false); // bug? function not found
}

bool ShaderLanguage::PropagateFunctionCallSamplerBuiltinReference(const std::string &name,
                                                                  int argument,
                                                                  const std::string &builtin) {
    for (int i = 0; i < std::ssize(m_Shader->vfunctions); i++) {
        if (m_Shader->vfunctions[i].name == name) {
            RUNIC_SHADER_FAIL_INDEX_V(argument, std::ssize(m_Shader->vfunctions[i].function->arguments),
                                      false);
            FunctionNode::Argument *arg = &m_Shader->vfunctions[i].function->arguments[argument];
            if (arg->texArgumentCheck) {
                SetError(std::format("Sampler argument {} of function '{}' called more than once "
                                     "using both built-ins and uniform textures, this is not "
                                     "supported (use either one or the other).",
                                     argument, std::string(name)));
                return false;
            } else if (arg->texBuiltinCheck) {
                // was checked, verify that the built-in is the same
                if (arg->texBuiltin == builtin) {
                    return true;
                } else {
                    SetError(std::format(
                        "Sampler argument {} of function '{}' called more than once using "
                        "different built-ins. Only calling with the same built-in is supported.",
                        argument, std::string(name)));
                    return false;
                }
            } else {
                arg->texBuiltinCheck = true;
                arg->texBuiltin = builtin;

                for (auto &E : arg->texArgumentConnect) {
                    for (const int &F : E.second) {
                        if (!PropagateFunctionCallSamplerBuiltinReference(E.first, F, builtin)) {
                            return false;
                        }
                    }
                }
                return true;
            }
        }
    }
    RUNIC_SHADER_FAIL_V(false); // bug? function not found
}

ShaderStatus ShaderLanguage::ParseArraySize(BlockNode *block, const FunctionInfo &functionInfo,
                                            bool forbidUnknownSize, Node **outSizeExpression,
                                            int *outArraySize, bool *outUnknownSize) {
    bool error = false;
    if (outArraySize != nullptr && *outArraySize > 0) {
        error = true;
    }
    if (outUnknownSize != nullptr && *outUnknownSize) {
        error = true;
    }
    if (error) {
        SetError("Array size is already defined.");
        return ShaderStatus::ParseError;
    }

    TkPos pos = GetTkpos();
    Token tk = GetToken();

    if (tk.type == TK_BRACKET_CLOSE) {
        if (forbidUnknownSize) {
            SetError("Unknown array size is forbidden in that context.");
            return ShaderStatus::ParseError;
        }
        if (outUnknownSize != nullptr) {
            *outUnknownSize = true;
        }
    } else {
        SetTkpos(pos);

        int arraySize = 0;
        Node *expr = ParseAndReduceExpression(block, functionInfo);

        if (expr) {
            std::vector<Scalar> values = GetNodeValues(block, functionInfo, expr);

            if (!values.empty()) {
                switch (expr->GetDatatype()) {
                case TYPE_INT: {
                    arraySize = values[0].sint;
                } break;
                case TYPE_UINT: {
                    arraySize = (int)values[0].uint;
                } break;
                default: {
                } break;
                }
            }

            if (outSizeExpression != nullptr) {
                *outSizeExpression = expr;
            }
        }

        if (arraySize <= 0) {
            SetError("Expected a positive integer constant.");
            return ShaderStatus::ParseError;
        }

        tk = GetToken();
        if (tk.type != TK_BRACKET_CLOSE) {
            SetExpectedError("]");
            return ShaderStatus::ParseError;
        }

        if (outArraySize != nullptr) {
            *outArraySize = arraySize;
        }
    }
    return ShaderStatus::Ok;
}

ShaderLanguage::Node *ShaderLanguage::ParseArrayConstructor(BlockNode *block,
                                                            const FunctionInfo &functionInfo) {
    DataType type = TYPE_VOID;
    std::string structName = "";
    int arraySize = 0;
    bool autoSize = false;
    bool undefinedSize = false;
    Token tk = GetToken();

    if (tk.type == TK_CURLY_BRACKET_OPEN) {
        autoSize = true;
    } else {
        if (m_Shader->structs.contains(tk.text)) {
            type = TYPE_STRUCT;
            structName = tk.text;
        } else {
            if (!IsTokenVariableDatatype(tk.type)) {
                SetError("Invalid data type for the array.");
                return nullptr;
            }
            type = GetTokenDatatype(tk.type);
        }
        tk = GetToken();
        if (tk.type == TK_BRACKET_OPEN) {
            ShaderStatus error =
                ParseArraySize(block, functionInfo, false, nullptr, &arraySize, &undefinedSize);
            if (error != ShaderStatus::Ok) {
                return nullptr;
            }
            tk = GetToken();
        } else {
            SetExpectedError("[");
            return nullptr;
        }
    }

    ArrayConstructNode *an = AllocNode<ArrayConstructNode>();

    if (tk.type == TK_PARENTHESIS_OPEN || autoSize) { // initialization
        int idx = 0;
        while (true) {
            Node *n = ParseAndReduceExpression(block, functionInfo);
            if (!n) {
                return nullptr;
            }

            // define type by using the first member
            if (autoSize && idx == 0) {
                type = n->GetDatatype();
                if (type == TYPE_STRUCT) {
                    structName = n->GetDatatypeName();
                }
            } else {
                if (!CompareDatatypes(type, structName, 0, n->GetDatatype(), n->GetDatatypeName(),
                                      0)) {
                    return nullptr;
                }
            }

            tk = GetToken();
            if (tk.type == TK_COMMA) {
                an->initializer.push_back(n);
            } else if (!autoSize && tk.type == TK_PARENTHESIS_CLOSE) {
                an->initializer.push_back(n);
                break;
            } else if (autoSize && tk.type == TK_CURLY_BRACKET_CLOSE) {
                an->initializer.push_back(n);
                break;
            } else {
                if (autoSize) {
                    SetExpectedError("}", ",");
                } else {
                    SetExpectedError(")", ",");
                }
                return nullptr;
            }
            idx++;
        }
        if (!autoSize && !undefinedSize && std::ssize(an->initializer) != arraySize) {
            SetError(std::format("Array size mismatch. Expected {} elements (found {}).", arraySize,
                                 std::ssize(an->initializer)));
            return nullptr;
        }
    } else {
        SetError("Expected array initialization.");
        return nullptr;
    }

    an->datatype = type;
    an->structName = structName;
    return an;
}

ShaderLanguage::Node *ShaderLanguage::ParseArrayConstructor(BlockNode *block,
                                                            const FunctionInfo &functionInfo,
                                                            DataType inType,
                                                            const std::string &inStructName,
                                                            int inArraySize) {
    DataType type = TYPE_VOID;
    std::string structName = "";
    int arraySize = 0;
    bool autoSize = false;
    TkPos prevPos = GetTkpos();
    Token tk = GetToken();

    if (tk.type == TK_CURLY_BRACKET_OPEN) {
        autoSize = true;
    } else {
        if (m_Shader->structs.contains(tk.text)) {
            type = TYPE_STRUCT;
            structName = tk.text;
        } else {
            if (!IsTokenVariableDatatype(tk.type)) {
                SetTkpos(prevPos);

                Node *n = ParseAndReduceExpression(block, functionInfo);

                if (!n) {
                    SetError("Invalid data type for the array.");
                    return nullptr;
                }

                if (!CompareDatatypes(inType, inStructName, inArraySize, n->GetDatatype(),
                                      n->GetDatatypeName(), n->GetArraySize())) {
                    return nullptr;
                }
                return n;
            }
            type = GetTokenDatatype(tk.type);
        }
        tk = GetToken();
        if (tk.type == TK_BRACKET_OPEN) {
            bool isUnknownSize = false;
            ShaderStatus error =
                ParseArraySize(block, functionInfo, false, nullptr, &arraySize, &isUnknownSize);
            if (error != ShaderStatus::Ok) {
                return nullptr;
            }
            if (isUnknownSize) {
                arraySize = inArraySize;
            }
            tk = GetToken();
        } else {
            SetExpectedError("[");
            return nullptr;
        }

        if (type != inType || structName != inStructName || arraySize != inArraySize) {
            std::string from;
            if (type == TYPE_STRUCT) {
                from += structName;
            } else {
                from += GetDatatypeName(type);
            }
            from += "[";
            from += std::to_string(arraySize);
            from += "]'";

            std::string to;
            if (type == TYPE_STRUCT) {
                to += inStructName;
            } else {
                to += GetDatatypeName(inType);
            }
            to += "[";
            to += std::to_string(inArraySize);
            to += "]'";

            SetError(std::format("Cannot convert from '{}' to '{}'.", from, to));
            return nullptr;
        }
    }

    ArrayConstructNode *an = AllocNode<ArrayConstructNode>();
    an->datatype = inType;
    an->structName = inStructName;

    if (tk.type == TK_PARENTHESIS_OPEN || autoSize) { // initialization
        while (true) {
            Node *n = ParseAndReduceExpression(block, functionInfo);
            if (!n) {
                return nullptr;
            }

            if (!CompareDatatypes(inType, inStructName, 0, n->GetDatatype(), n->GetDatatypeName(),
                                  n->GetArraySize())) {
                return nullptr;
            }

            tk = GetToken();
            if (tk.type == TK_COMMA) {
                an->initializer.push_back(n);
            } else if (!autoSize && tk.type == TK_PARENTHESIS_CLOSE) {
                an->initializer.push_back(n);
                break;
            } else if (autoSize && tk.type == TK_CURLY_BRACKET_CLOSE) {
                an->initializer.push_back(n);
                break;
            } else {
                if (autoSize) {
                    SetExpectedError("}", ",");
                } else {
                    SetExpectedError(")", ",");
                }
                return nullptr;
            }
        }
        if (std::ssize(an->initializer) != inArraySize) {
            SetError(std::format("Array size mismatch. Expected {} elements (found {}).",
                                 inArraySize, std::ssize(an->initializer)));
            return nullptr;
        }
    } else {
        SetError("Expected array initialization.");
        return nullptr;
    }

    return an;
}

ShaderLanguage::Node *
ShaderLanguage::ParseExpression(BlockNode *block, const FunctionInfo &functionInfo,
                                const ExpressionInfo *previousExpressionInfo) {
    std::vector<Expression> expression;

    // std::vector<TokenType> operators;
    bool checkPositionWrite =
        m_CheckWarnings && HAS_WARNING(ShaderWarning::MAGIC_POSITION_WRITE_FLAG);
    checkPositionWrite = checkPositionWrite && std::string(m_ShaderTypeIdentifier) == "spatial" &&
                         m_CurrentFunction == "vertex";

    while (true) {
        Node *expr = nullptr;
        TkPos prepos = GetTkpos();
        Token tk = GetToken();
        TkPos pos = GetTkpos();

        bool isConst = false;

        if (tk.type == TK_PARENTHESIS_OPEN) {
            // handle subexpression

            expr = ParseAndReduceExpression(block, functionInfo);
            if (!expr) {
                return nullptr;
            }

            tk = GetToken();

            if (tk.type != TK_PARENTHESIS_CLOSE) {
                SetError("Expected ')' in expression.");
                return nullptr;
            }

        } else if (tk.type == TK_FLOAT_CONSTANT) {
            ConstantNode *constant = AllocNode<ConstantNode>();
            Scalar v;
            v.real = static_cast<float>(tk.constant);
            constant->values.push_back(v);
            constant->datatype = TYPE_FLOAT;
            expr = constant;

        } else if (tk.type == TK_INT_CONSTANT) {
            ConstantNode *constant = AllocNode<ConstantNode>();
            Scalar v;
            v.sint = static_cast<std::int32_t>(tk.constant);
            constant->values.push_back(v);
            constant->datatype = TYPE_INT;
            expr = constant;

        } else if (tk.type == TK_UINT_CONSTANT) {
            ConstantNode *constant = AllocNode<ConstantNode>();
            Scalar v;
            v.uint = static_cast<std::uint32_t>(tk.constant);
            constant->values.push_back(v);
            constant->datatype = TYPE_UINT;
            expr = constant;

        } else if (tk.type == TK_TRUE) {
            // handle true constant
            ConstantNode *constant = AllocNode<ConstantNode>();
            Scalar v;
            v.boolean = true;
            constant->values.push_back(v);
            constant->datatype = TYPE_BOOL;
            expr = constant;

        } else if (tk.type == TK_FALSE) {
            // handle false constant
            ConstantNode *constant = AllocNode<ConstantNode>();
            Scalar v;
            v.boolean = false;
            constant->values.push_back(v);
            constant->datatype = TYPE_BOOL;
            expr = constant;

        } else if (tk.type == TK_TYPE_VOID) {
            // make sure void is not used in expression
            SetError("Void value not allowed in expression.");
            return nullptr;
        } else if (IsTokenNonvoidDatatype(tk.type) || tk.type == TK_CURLY_BRACKET_OPEN) {
            if (tk.type == TK_CURLY_BRACKET_OPEN) {
                // array constructor

                SetTkpos(prepos);
                expr = ParseArrayConstructor(block, functionInfo);
            } else {
                DataType datatype;
                DataPrecision precision = PRECISION_DEFAULT;

                if (IsTokenPrecision(tk.type)) {
                    precision = GetTokenPrecision(tk.type);
                    tk = GetToken();
                }

                datatype = GetTokenDatatype(tk.type);
                if (precision != PRECISION_DEFAULT &&
                    ValidatePrecision(datatype, precision) != ShaderStatus::Ok) {
                    return nullptr;
                }

                tk = GetToken();

                if (tk.type == TK_BRACKET_OPEN) {
                    // array constructor

                    SetTkpos(prepos);
                    expr = ParseArrayConstructor(block, functionInfo);
                } else {
                    if (tk.type != TK_PARENTHESIS_OPEN) {
                        SetError("Expected '(' after the type name.");
                        return nullptr;
                    }
                    // basic type constructor

                    OperatorNode *func = AllocNode<OperatorNode>();
                    func->op = OP_CONSTRUCT;

                    if (precision != PRECISION_DEFAULT) {
                        func->returnPrecisionCache = precision;
                    }

                    VariableNode *funcname = AllocNode<VariableNode>();
                    funcname->name = GetDatatypeName(datatype);
                    func->arguments.push_back(funcname);

                    int carg = -1;

                    bool ok = ParseFunctionArguments(block, functionInfo, func, &carg);

                    if (carg >= 0) {
                        m_CompletionType = COMPLETION_CALL_ARGUMENTS;
                        m_CompletionLine = m_TkLine;
                        m_CompletionBlock = block;
                        m_CompletionFunction = funcname->name;
                        m_CompletionArgument = carg;
                    }

                    if (!ok) {
                        return nullptr;
                    }

                    if (!ValidateFunctionCall(block, functionInfo, func, &func->returnCache,
                                              &func->structName)) {
                        SetError(std::format("No matching constructor found for: '{}'.",
                                             std::string(funcname->name)));
                        return nullptr;
                    }

                    expr = ReduceExpression(block, func);
                }
            }
        } else if (tk.type == TK_IDENTIFIER) {
            SetTkpos(prepos);

            std::string identifier;

            StructNode *pstruct = nullptr;
            bool structInit = false;

            GetCompletableIdentifier(block, COMPLETION_IDENTIFIER, identifier);

            if (m_Shader->structs.contains(identifier)) {
                pstruct = m_Shader->structs[identifier].shaderStruct;
                structInit = true;
            }

            tk = GetToken();
            if (tk.type == TK_PARENTHESIS_OPEN) {
                if (structInit) { // a struct constructor

                    const std::string &name = identifier;

                    OperatorNode *func = AllocNode<OperatorNode>();
                    func->op = OP_STRUCT;
                    func->structName = name;
                    func->returnCache = TYPE_STRUCT;
                    VariableNode *funcname = AllocNode<VariableNode>();
                    funcname->name = name;
                    func->arguments.push_back(funcname);

                    for (auto E = pstruct->members.begin(); E != pstruct->members.end(); ++E) {
                        Node *nexpr;

                        if ((*E)->arraySize != 0) {
                            nexpr =
                                ParseArrayConstructor(block, functionInfo, (*E)->GetDatatype(),
                                                      (*E)->structName, (*E)->arraySize);
                            if (!nexpr) {
                                return nullptr;
                            }
                        } else {
                            nexpr = ParseAndReduceExpression(block, functionInfo);
                            if (!nexpr) {
                                return nullptr;
                            }
                            if (!CompareDatatypesInNodes((*E), nexpr)) {
                                return nullptr;
                            }
                        }

                        if (std::next(E) != pstruct->members.end()) {
                            tk = GetToken();
                            if (tk.type != TK_COMMA) {
                                SetExpectedError(",");
                                return nullptr;
                            }
                        }
                        func->arguments.push_back(nexpr);
                    }
                    tk = GetToken();
                    if (tk.type != TK_PARENTHESIS_CLOSE) {
                        SetExpectedError(")");
                        return nullptr;
                    }

                    expr = func;

                } else { // a function call

                    // Non-builtin function call is forbidden for constant declaration.
                    if (m_IsConstDecl) {
                        if (m_Shader->functions.contains(identifier)) {
                            SetError("Expected constant expression.");
                            return nullptr;
                        }
                    }

                    const std::string &rname = identifier;
                    std::string name = identifier;

                    OperatorNode *func = AllocNode<OperatorNode>();
                    func->op = OP_CALL;

                    VariableNode *funcname = AllocNode<VariableNode>();
                    funcname->name = name;
                    funcname->rname = name;

                    func->arguments.push_back(funcname);

                    int carg = -1;

                    bool ok = ParseFunctionArguments(block, functionInfo, func, &carg);

                    // Check if block has a variable with the same name as function to prevent
                    // shader crash.
                    ShaderLanguage::BlockNode *bnode = block;
                    while (bnode) {
                        if (bnode->variables.contains(name)) {
                            SetError("Expected a function name.");
                            return nullptr;
                        }
                        bnode = bnode->parentBlock;
                    }

                    std::int64_t argCount = std::ssize(func->arguments);
                    std::int64_t argCount2 = std::ssize(func->arguments) - 1;

                    // Test if function was parsed first.
                    int functionIndex = -1;
                    for (int i = 0, maxValidArgs = 0; i < std::ssize(m_Shader->vfunctions); i++) {
                        if (!m_Shader->vfunctions[i].callable ||
                            m_Shader->vfunctions[i].rname != rname ||
                            argCount2 != std::ssize(m_Shader->vfunctions[i].function->arguments)) {
                            continue;
                        }

                        bool found = true;
                        int validArgs = 0;

                        // Search for correct overload.
                        for (int j = 1; j < argCount; j++) {
                            const FunctionNode::Argument &a =
                                m_Shader->vfunctions[i].function->arguments[j - 1];
                            Node *b = func->arguments[j];

                            if (a.type == b->GetDatatype() && a.arraySize == b->GetArraySize()) {
                                if (a.type == TYPE_STRUCT) {
                                    if (a.structName != b->GetDatatypeName()) {
                                        found = false;
                                        break;
                                    } else {
                                        validArgs++;
                                    }
                                } else {
                                    validArgs++;
                                }
                            } else {
                                if (m_FunctionOverloadCount[rname] == 0 &&
                                    GetScalarType(a.type) == a.type &&
                                    b->type == Node::NODE_TYPE_CONSTANT && a.arraySize == 0 &&
                                    ConvertConstant(static_cast<ConstantNode *>(b), a.type)) {
                                    // Implicit cast if no overloads.
                                    continue;
                                }
                                found = false;
                                break;
                            }
                        }

                        // Using the best match index for completion hint if the function not found.
                        if (validArgs > maxValidArgs) {
                            name = m_Shader->vfunctions[i].name;
                            funcname->name = name;
                            maxValidArgs = validArgs;
                        }

                        if (!found) {
                            continue;
                        }

                        // Add to current function as dependency.
                        for (int j = 0; j < std::ssize(m_Shader->vfunctions); j++) {
                            if (m_Shader->vfunctions[j].name == m_CurrentFunction) {
                                m_Shader->vfunctions[j].usesFunction.insert(name);
                                break;
                            }
                        }

                        name = m_Shader->vfunctions[i].name;
                        funcname->name = name;

                        // See if texture arguments must connect.
                        functionIndex = i;
                        break;
                    }

                    if (carg >= 0) {
                        m_CompletionType = COMPLETION_CALL_ARGUMENTS;
                        m_CompletionLine = m_TkLine;
                        m_CompletionBlock = block;
                        m_CompletionFunction = funcname->name;
                        m_CompletionArgument = carg;
                    }

                    if (!ok) {
                        return nullptr;
                    }

                    if (name != m_CurrentFunction) { // Recursion is not allowed.
                        // Register call.
                        if (m_CallsInfo.contains(name)) {
                            m_CallsInfo[m_CurrentFunction].calls.push_back(&m_CallsInfo[name]);
                        }

                        bool isBuiltin = false;

                        if (m_IsSupportedFragOnlyFuncs && m_Stages) {
                            for (const auto &E : *m_Stages) {
                                if (E.second.stageFunctions.contains(name)) {
                                    // Register usage of the restricted stage function.
                                    m_CallsInfo[m_CurrentFunction].usesRestrictedItems.push_back(
                                        std::pair<std::string, CallInfo::Item>(
                                            name, CallInfo::Item(CallInfo::Item::ITEM_TYPE_BUILTIN,
                                                                 GetTkpos())));
                                    isBuiltin = true;
                                    break;
                                }
                            }
                        }

                        if (!isBuiltin) {
                            int idx = 0;
                            while (m_FragOnlyFuncDefs[idx].name) {
                                if (m_FragOnlyFuncDefs[idx].name == name) {
                                    // If a built-in function not found for the current shader type,
                                    // then it shouldn't be parsed further.
                                    if (!m_IsSupportedFragOnlyFuncs) {
                                        SetError(
                                            std::format("Built-in function '{}' is not supported "
                                                        "for the '{}' shader type.",
                                                        name, m_ShaderTypeIdentifier));
                                        return nullptr;
                                    }
                                    // Register usage of the restricted function.
                                    m_CallsInfo[m_CurrentFunction].usesRestrictedItems.push_back(
                                        std::pair<std::string, CallInfo::Item>(
                                            name, CallInfo::Item(CallInfo::Item::ITEM_TYPE_BUILTIN,
                                                                 GetTkpos())));
                                    isBuiltin = true;
                                    break;
                                }
                                idx++;
                            }
                        }

                        // Recursively checks for the restricted function call.
                        if (m_IsSupportedFragOnlyFuncs && m_CurrentFunction == "vertex" &&
                            m_Stages->contains(m_CurrentFunction) &&
                            !ValidateRestrictedFunc(name, &m_CallsInfo[m_CurrentFunction],
                                                    isBuiltin)) {
                            return nullptr;
                        }
                    }

                    bool isCustomFunc = false;
                    if (!ValidateFunctionCall(block, functionInfo, func, &func->returnCache,
                                              &func->structName, &isCustomFunc)) {
                        SetError(std::format("No matching function found for: '{}'.",
                                             std::string(funcname->rname)));
                        return nullptr;
                    }
                    m_CompletionClass = TAG_GLOBAL; // reset sub-class
                    if (functionIndex >= 0) {
                        // connect texture arguments, so we can cache in the
                        // argument what type of filter and repeat to use

                        FunctionNode *callFunction = m_Shader->vfunctions[functionIndex].function;
                        if (callFunction) {
                            func->returnCache = callFunction->GetDatatype();
                            func->structName = callFunction->GetDatatypeName();
                            func->returnArraySize = callFunction->GetArraySize();

                            // get current base function
                            FunctionNode *baseFunction = nullptr;
                            {
                                BlockNode *b = block;

                                while (b) {
                                    if (b->parentFunction) {
                                        baseFunction = b->parentFunction;
                                        break;
                                    } else {
                                        b = b->parentBlock;
                                    }
                                }
                            }

                            RUNIC_SHADER_FAIL_NULL_V(baseFunction, nullptr); // Bug, wtf.

                            for (int i = 0; i < std::ssize(callFunction->arguments); i++) {
                                int argidx = i + 1;
                                if (argidx < argCount) {
                                    bool error = false;
                                    Node *n = func->arguments[argidx];
                                    ArgumentQualifier argQual =
                                        callFunction->arguments[i].qualifier;
                                    bool isOutArg =
                                        argQual != ArgumentQualifier::ARGUMENT_QUALIFIER_IN;

                                    if (n->type == Node::NODE_TYPE_VARIABLE ||
                                        n->type == Node::NODE_TYPE_ARRAY) {
                                        std::string varname;

                                        if (n->type == Node::NODE_TYPE_VARIABLE) {
                                            VariableNode *vn = static_cast<VariableNode *>(n);
                                            varname = vn->name;
                                        } else { // TYPE_ARRAY
                                            ArrayNode *an = static_cast<ArrayNode *>(n);
                                            varname = an->name;
                                        }

                                        if (m_Shader->varyings.contains(varname)) {
                                            switch (m_Shader->varyings[varname].stage) {
                                            case ShaderNode::Varying::STAGE_UNKNOWN:
                                                if (isOutArg) {
                                                    error = true;
                                                }
                                                break;
                                            case ShaderNode::Varying::STAGE_VERTEX:
                                                if (isOutArg &&
                                                    m_CurrentFunction != m_VaryingFunctionNames
                                                                             .vertex) { // inout/out
                                                    error = true;
                                                }
                                                break;
                                            case ShaderNode::Varying::STAGE_FRAGMENT:
                                                if (!isOutArg) {
                                                    if (m_CurrentFunction !=
                                                            m_VaryingFunctionNames.fragment &&
                                                        m_CurrentFunction !=
                                                            m_VaryingFunctionNames.light) {
                                                        error = true;
                                                    }
                                                } else if (m_CurrentFunction !=
                                                           m_VaryingFunctionNames
                                                               .fragment) { // inout/out
                                                    error = true;
                                                }
                                                break;
                                            default:
                                                break;
                                            }

                                            if (error) {
                                                SetError(std::format(
                                                    "Varying '{}' cannot be passed for the '{}' "
                                                    "parameter in that context.",
                                                    varname, GetQualifierStr(argQual)));
                                                return nullptr;
                                            }
                                        }
                                    }

                                    bool isConstArg = callFunction->arguments[i].isConst;

                                    if (isConstArg || isOutArg) {
                                        std::string varname;

                                        if (n->type == Node::NODE_TYPE_CONSTANT ||
                                            n->type == Node::NODE_TYPE_OPERATOR ||
                                            n->type == Node::NODE_TYPE_ARRAY_CONSTRUCT) {
                                            if (!isConstArg) {
                                                error = true;
                                            }
                                        } else if (n->type == Node::NODE_TYPE_ARRAY) {
                                            ArrayNode *an = static_cast<ArrayNode *>(n);
                                            if (!isConstArg &&
                                                (an->callExpression != nullptr || an->isConst)) {
                                                error = true;
                                            }
                                            varname = an->name;
                                        } else if (n->type == Node::NODE_TYPE_VARIABLE) {
                                            VariableNode *vn = static_cast<VariableNode *>(n);
                                            if (vn->isConst && !isConstArg) {
                                                error = true;
                                            }
                                            varname = vn->name;
                                        } else if (n->type == Node::NODE_TYPE_MEMBER) {
                                            MemberNode *mn = static_cast<MemberNode *>(n);
                                            if (mn->basetypeConst && isOutArg) {
                                                error = true;
                                            }
                                        }
                                        if (!error && varname != std::string()) {
                                            if (m_Shader->constants.contains(varname)) {
                                                error = true;
                                            } else if (m_Shader->uniforms.contains(varname)) {
                                                error = true;
                                            } else if (functionInfo.builtIns.contains(varname)) {
                                                BuiltInInfo info = functionInfo.builtIns.at(varname);
                                                if (info.constant) {
                                                    error = true;
                                                }
                                            }
                                        }

                                        if (error) {
                                            SetError(std::format("A constant value cannot be "
                                                                 "passed for the '{}' parameter.",
                                                                 GetQualifierStr(argQual)));
                                            return nullptr;
                                        }
                                    }
                                    if (IsSamplerType(callFunction->arguments[i].type)) {
                                        // Let's see where our argument comes from.
                                        std::string varname;
                                        if (n->type == Node::NODE_TYPE_VARIABLE) {
                                            VariableNode *vn = static_cast<VariableNode *>(n);
                                            varname = vn->name;
                                        } else if (n->type == Node::NODE_TYPE_ARRAY) {
                                            ArrayNode *an = static_cast<ArrayNode *>(n);
                                            varname = an->name;
                                        }

                                        if (m_Shader->uniforms.contains(varname)) {
                                            // being sampler, this either comes from a uniform
                                            ShaderNode::Uniform *u = &m_Shader->uniforms[varname];
                                            RUNIC_SHADER_CONTINUE(
                                                u->type != callFunction->arguments[i]
                                                               .type); // this should have been
                                                                       // validated previously

                                            if (kXrEnabled &&
                                                isCustomFunc) {
                                                ShaderNode::Uniform::Hint hint = u->hint;

                                                if (hint ==
                                                        ShaderNode::Uniform::HINT_DEPTH_TEXTURE ||
                                                    hint ==
                                                        ShaderNode::Uniform::HINT_SCREEN_TEXTURE ||
                                                    hint == ShaderNode::Uniform::
                                                                HINT_NORMAL_ROUGHNESS_TEXTURE) {
                                                    SetError(std::format(
                                                        "Unable to pass a multiview texture "
                                                        "sampler as a parameter to a custom "
                                                        "function. Consider sampling it in the "
                                                        "main function and then passing the "
                                                        "vector result to the custom function.",
                                                        GetUniformHintName(hint)));
                                                    return nullptr;
                                                }
                                            }

                                            // propagate
                                            if (!PropagateFunctionCallSamplerUniformSettings(
                                                    name, i, u->filter, u->repeat, u->hint)) {
                                                return nullptr;
                                            }
                                        } else if (functionInfo.builtIns.contains(varname)) {
                                            if (isCustomFunc && varname == "RADIANCE") {
                                                SetError("Unable to pass RADIANCE texture sampler "
                                                         "as a parameter to a custom function. "
                                                         "Consider sampling it in the main "
                                                         "function and then passing the vector "
                                                         "result to the custom function.");
                                                return nullptr;
                                            }

                                            // a built-in
                                            if (!PropagateFunctionCallSamplerBuiltinReference(
                                                    name, i, varname)) {
                                                return nullptr;
                                            }
                                        } else {
                                            // or this comes from an argument, but nothing else can
                                            // be a sampler
                                            bool found = false;
                                            for (int j = 0; j < std::ssize(baseFunction->arguments);
                                                 j++) {
                                                if (baseFunction->arguments[j].name == varname) {
                                                    if (!baseFunction->arguments[j]
                                                             .texArgumentConnect.contains(
                                                                 callFunction->name)) {
                                                        baseFunction->arguments[j]
                                                            .texArgumentConnect[callFunction
                                                                                    ->name] =
                                                            std::unordered_set<int>();
                                                    }
                                                    baseFunction->arguments[j]
                                                        .texArgumentConnect[callFunction->name]
                                                        .insert(i);
                                                    found = true;
                                                    break;
                                                }
                                            }
                                            RUNIC_SHADER_CONTINUE(!found);
                                        }
                                    }
                                } else {
                                    break;
                                }
                            }
                        }
                    }
                    expr = func;
                    if (m_CheckWarnings && isCustomFunc) {
                        std::string funcName;

                        if (block && block->parentFunction) {
                            funcName = block->parentFunction->name;
                        }

                        ParseUsedIdentifier(name, IdentifierType::IDENTIFIER_FUNCTION, funcName);
                    }
                }
            } else {
                // an identifier

                m_LastName = identifier;
                m_LastType = IDENTIFIER_MAX;
                SetTkpos(pos);

                DataType dataType = TYPE_MAX;
                IdentifierType identType = IDENTIFIER_MAX;
                int arraySize = 0;
                std::string structName;
                bool isLocal = false;

                if (block && block->blockTag != SubClassTag::TAG_GLOBAL) {
                    int idx = 0;
                    bool found = false;

                    while (m_BuiltinFuncDefs[idx].name) {
                        if (m_BuiltinFuncDefs[idx].tag == block->blockTag &&
                            m_BuiltinFuncDefs[idx].name == identifier) {
                            found = true;
                            break;
                        }
                        idx++;
                    }
                    if (!found) {
                        SetError(std::format("Unknown identifier in expression: '{}'.",
                                             std::string(identifier)));
                        return nullptr;
                    }
                } else {
                    if (!FindIdentifier(block, false, functionInfo, identifier, &dataType,
                                        &identType, &isConst, &arraySize, &structName)) {
                        if (identifier == "SCREEN_TEXTURE" || identifier == "DEPTH_TEXTURE" ||
                            identifier == "NORMAL_ROUGHNESS_TEXTURE") {
                            std::string name = std::string(identifier);
                            std::string nameLower = ToLower(name);
                            SetError(
                                std::format("{} has been removed in favor of using hint_{} with a "
                                            "uniform.\nTo continue with minimal code changes add "
                                            "'uniform sampler2D {} : hint_{}, "
                                            "filter_linear_mipmap;' near the top of your shader.",
                                            name, nameLower, name, nameLower));
                            return nullptr;
                        }
                        SetError(std::format("Unknown identifier in expression: '{}'.",
                                             std::string(identifier)));
                        return nullptr;
                    }
                    if (m_IsConstDecl && !isConst) {
                        SetError("Expected constant expression.");
                        return nullptr;
                    }
                    if (identType == IDENTIFIER_FUNCTION) {
                        SetError(std::format("Can't use function as identifier: '{}'.",
                                             std::string(identifier)));
                        return nullptr;
                    }
                    if (m_CheckWarnings) {
                        std::string funcName;
                        BlockNode *b = block;

                        while (b) {
                            if (b->parentFunction) {
                                funcName = b->parentFunction->name;
                                break;
                            } else {
                                b = b->parentBlock;
                            }
                        }

                        ParseUsedIdentifier(identifier, identType, funcName);
                    }
                    if (identType == IDENTIFIER_VARYING) {
                        TkPos prevPos = GetTkpos();
                        Token nextToken = GetToken();

                        // An array of varyings.
                        if (nextToken.type == TK_BRACKET_OPEN) {
                            GetToken(); // Pass constant.
                            GetToken(); // Pass TK_BRACKET_CLOSE.
                            nextToken = GetToken();
                        }
                        SetTkpos(prevPos);

                        ShaderNode::Varying &var = m_Shader->varyings[identifier];
                        m_CallsInfo[m_CurrentFunction].usesRestrictedItems.push_back(
                            std::pair<std::string, CallInfo::Item>(
                                identifier,
                                CallInfo::Item(CallInfo::Item::ITEM_TYPE_VARYING, prevPos)));

                        std::string error;
                        if (IsTokenOperatorAssign(nextToken.type)) {
                            if (!ValidateVaryingAssign(m_Shader->varyings[identifier], &error)) {
                                SetError(error);
                                return nullptr;
                            }
                        } else {
                            if (var.stage == ShaderNode::Varying::STAGE_UNKNOWN &&
                                var.type < TYPE_INT) {
                                if (m_CurrentFunction == m_VaryingFunctionNames.vertex) {
                                    SetError(std::format("Varying with '{}' data type may only be "
                                                         "used in the '{}' function.",
                                                         GetDatatypeName(var.type), "fragment"));
                                } else {
                                    SetError(std::format("Varying '{}' must be assigned in the "
                                                         "'{}' function first.",
                                                         identifier, "fragment"));
                                }
                                return nullptr;
                            }
                        }
                    }
                    if (checkPositionWrite && identType == IDENTIFIER_BUILTIN_VAR) {
                        if (std::string(identifier) == "POSITION") {
                            // Check if the user wrote "POSITION = vec4(VERTEX," and warn if they
                            // did.
                            TkPos prevPos = GetTkpos();
                            if (GetToken().type == TK_OP_ASSIGN &&
                                GetToken().type == TK_TYPE_VEC4 &&
                                GetToken().type == TK_PARENTHESIS_OPEN &&
                                GetToken().text == "VERTEX" && GetToken().type == TK_COMMA) {
                                AddLineWarning(ShaderWarning::MAGIC_POSITION_WRITE);
                            }

                            // Reset the position so compiling can continue as normal.
                            SetTkpos(prevPos);
                        }
                    }
                    if (isConst) {
                        m_LastType = IDENTIFIER_CONSTANT;
                    } else {
                        m_LastType = identType;
                    }

                    isLocal = identType == IDENTIFIER_LOCAL_VAR ||
                              identType == IDENTIFIER_FUNCTION_ARGUMENT;
                }

                Node *indexExpression = nullptr;
                Node *callExpression = nullptr;
                Node *assignExpression = nullptr;

                if (arraySize > 0) {
                    prepos = GetTkpos();
                    tk = GetToken();

                    if (tk.type == TK_OP_ASSIGN) {
                        if (isConst) {
                            SetError("Constants cannot be modified.");
                            return nullptr;
                        }
                        assignExpression = ParseArrayConstructor(block, functionInfo, dataType,
                                                                 structName, arraySize);
                        if (!assignExpression) {
                            return nullptr;
                        }
                    } else if (tk.type == TK_PERIOD) {
                        m_CompletionClass = TAG_ARRAY;
                        if (block != nullptr) {
                            block->blockTag = SubClassTag::TAG_ARRAY;
                        }
                        callExpression = ParseAndReduceExpression(block, functionInfo);
                        if (block != nullptr) {
                            block->blockTag = SubClassTag::TAG_GLOBAL;
                        }
                        if (!callExpression) {
                            return nullptr;
                        }
                    } else if (tk.type == TK_BRACKET_OPEN) { // indexing
                        indexExpression = ParseAndReduceExpression(block, functionInfo);
                        if (!indexExpression) {
                            return nullptr;
                        }

                        if (indexExpression->GetArraySize() != 0 ||
                            (indexExpression->GetDatatype() != TYPE_INT &&
                             indexExpression->GetDatatype() != TYPE_UINT)) {
                            SetError("Only integer expressions are allowed for indexing.");
                            return nullptr;
                        }

                        if (indexExpression->type == Node::NODE_TYPE_CONSTANT) {
                            ConstantNode *cnode = static_cast<ConstantNode *>(indexExpression);
                            if (cnode) {
                                if (!cnode->values.empty()) {
                                    int value = cnode->values[0].sint;
                                    if (value < 0 || value >= arraySize) {
                                        SetError(std::format("Index [{}] out of range [{}..{}].",
                                                             value, 0, arraySize - 1));
                                        return nullptr;
                                    }
                                }
                            }
                        }

                        tk = GetToken();
                        if (tk.type != TK_BRACKET_CLOSE) {
                            SetExpectedError("]");
                            return nullptr;
                        }
                    } else {
                        SetTkpos(prepos);
                    }

                    ArrayNode *arrname = AllocNode<ArrayNode>();
                    arrname->name = identifier;
                    arrname->datatypeCache = dataType;
                    arrname->structName = structName;
                    arrname->indexExpression = indexExpression;
                    arrname->callExpression = callExpression;
                    arrname->assignExpression = assignExpression;
                    arrname->isConst = isConst;
                    arrname->arraySize = arraySize;
                    arrname->isLocal = isLocal;
                    expr = arrname;
                } else {
                    VariableNode *varname = AllocNode<VariableNode>();
                    varname->name = identifier;
                    varname->datatypeCache = dataType;
                    varname->isConst = isConst;
                    varname->structName = structName;
                    varname->isLocal = isLocal;
                    expr = varname;
                }
            }
        } else if (tk.type == TK_OP_ADD) {
            continue; // this one does nothing
        } else if (tk.type == TK_OP_SUB || tk.type == TK_OP_NOT || tk.type == TK_OP_BIT_INVERT ||
                   tk.type == TK_OP_INCREMENT || tk.type == TK_OP_DECREMENT) {
            Expression e;
            e.isOp = true;

            switch (tk.type) {
            case TK_OP_SUB:
                e.op = OP_NEGATE;
                break;
            case TK_OP_NOT:
                e.op = OP_NOT;
                break;
            case TK_OP_BIT_INVERT:
                e.op = OP_BIT_INVERT;
                break;
            case TK_OP_INCREMENT:
                e.op = OP_INCREMENT;
                break;
            case TK_OP_DECREMENT:
                e.op = OP_DECREMENT;
                break;
            default:
                RUNIC_SHADER_FAIL_V(nullptr);
            }

            expression.push_back(e);
            continue;
        } else {
            bool valid = false;
            if (block && block->blockType == BlockNode::BLOCK_TYPE_FOR_EXPRESSION &&
                tk.type == TK_PARENTHESIS_CLOSE) {
                valid = true;
                SetTkpos(prepos);

                OperatorNode *func = AllocNode<OperatorNode>();
                func->op = OP_EMPTY;
                expr = func;
            }
            if (!valid) {
                if (tk.type != TK_SEMICOLON) {
                    SetError(std::format("Expected expression, found: '{}'.", GetTokenText(tk)));
                    return nullptr;
                } else {
                    if (!block || (block->blockType != BlockNode::BLOCK_TYPE_FOR_INIT &&
                                   block->blockType != BlockNode::BLOCK_TYPE_FOR_CONDITION)) {
                        if (m_CheckWarnings && HAS_WARNING(ShaderWarning::FORMATTING_ERROR_FLAG)) {
                            AddLineWarning(ShaderWarning::FORMATTING_ERROR,
                                           "Empty statement. Remove ';' to fix this warning.");
                        }
                    }
                    SetTkpos(prepos);

                    OperatorNode *func = AllocNode<OperatorNode>();
                    func->op = OP_EMPTY;
                    expr = func;
                }
            }
        }

        RUNIC_SHADER_FAIL_NULL_V(expr, nullptr);

        /* ShaderStatus::Ok now see what's NEXT to the operator.. */

        while (true) {
            TkPos pos2 = GetTkpos();
            tk = GetToken();

            if (tk.type == TK_CURSOR) {
                // do nothing
            } else if (tk.type == TK_PERIOD) {
                std::uint32_t prevKeywordCompletionContext = m_KeywordCompletionContext;
                m_KeywordCompletionContext = CF_UNSPECIFIED;

                DataType dt = expr->GetDatatype();
                std::string st = expr->GetDatatypeName();

                if (!expr->IsIndexed() && expr->GetArraySize() > 0) {
                    m_CompletionClass = TAG_ARRAY;
                    if (block != nullptr) {
                        block->blockTag = SubClassTag::TAG_ARRAY;
                    }
                    Node *callExpression = ParseAndReduceExpression(block, functionInfo);
                    if (block != nullptr) {
                        block->blockTag = SubClassTag::TAG_GLOBAL;
                    }
                    if (!callExpression) {
                        return nullptr;
                    }
                    expr = callExpression;
                    break;
                }

                std::string identifier;
                if (GetCompletableIdentifier(
                        block, dt == TYPE_STRUCT ? COMPLETION_STRUCT : COMPLETION_INDEX,
                        identifier)) {
                    if (dt == TYPE_STRUCT) {
                        m_CompletionStruct = st;
                    } else {
                        m_CompletionBase = dt;
                    }
                }

                if (identifier == std::string()) {
                    SetError("Expected an identifier as a member.");
                    return nullptr;
                }
                std::string ident = identifier;

                bool ok = true;
                bool repeated = false;
                DataType memberType = TYPE_VOID;
                std::string memberStructName = "";
                int arraySize = 0;

                std::set<char> positionSymbols;
                std::set<char> colorSymbols;
                std::set<char> textureSymbols;

                bool mixError = false;

                switch (dt) {
                case TYPE_STRUCT: {
                    ok = false;
                    std::string memberName = std::string(ident.data());
                    if (m_Shader->structs.contains(st)) {
                        StructNode *n = m_Shader->structs[st].shaderStruct;
                        for (const MemberNode *E : n->members) {
                            if (std::string(E->name) == memberName) {
                                memberType = E->datatype;
                                arraySize = E->arraySize;
                                if (memberType == TYPE_STRUCT) {
                                    memberStructName = E->structName;
                                }
                                ok = true;
                                break;
                            }
                        }
                    }

                } break;
                case TYPE_BVEC2:
                case TYPE_IVEC2:
                case TYPE_UVEC2:
                case TYPE_VEC2: {
                    int l = ident.length();
                    if (l == 1) {
                        memberType = DataType(dt - 1);
                    } else if (l == 2) {
                        memberType = dt;
                    } else if (l == 3) {
                        memberType = DataType(dt + 1);
                    } else if (l == 4) {
                        memberType = DataType(dt + 2);
                    } else {
                        ok = false;
                        break;
                    }

                    const char *c = ident.data();
                    for (int i = 0; i < l; i++) {
                        switch (c[i]) {
                        case 'r':
                        case 'g':
                            if (std::ssize(positionSymbols) > 0 || std::ssize(textureSymbols) > 0) {
                                mixError = true;
                                break;
                            }
                            if (!colorSymbols.contains(c[i])) {
                                colorSymbols.insert(c[i]);
                            } else {
                                repeated = true;
                            }
                            break;
                        case 'x':
                        case 'y':
                            if (std::ssize(colorSymbols) > 0 || std::ssize(textureSymbols) > 0) {
                                mixError = true;
                                break;
                            }
                            if (!positionSymbols.contains(c[i])) {
                                positionSymbols.insert(c[i]);
                            } else {
                                repeated = true;
                            }
                            break;
                        case 's':
                        case 't':
                            if (std::ssize(colorSymbols) > 0 || std::ssize(positionSymbols) > 0) {
                                mixError = true;
                                break;
                            }
                            if (!textureSymbols.contains(c[i])) {
                                textureSymbols.insert(c[i]);
                            } else {
                                repeated = true;
                            }
                            break;
                        default:
                            ok = false;
                            break;
                        }
                    }

                } break;
                case TYPE_BVEC3:
                case TYPE_IVEC3:
                case TYPE_UVEC3:
                case TYPE_VEC3: {
                    int l = ident.length();
                    if (l == 1) {
                        memberType = DataType(dt - 2);
                    } else if (l == 2) {
                        memberType = DataType(dt - 1);
                    } else if (l == 3) {
                        memberType = dt;
                    } else if (l == 4) {
                        memberType = DataType(dt + 1);
                    } else {
                        ok = false;
                        break;
                    }

                    const char *c = ident.data();
                    for (int i = 0; i < l; i++) {
                        switch (c[i]) {
                        case 'r':
                        case 'g':
                        case 'b':
                            if (std::ssize(positionSymbols) > 0 || std::ssize(textureSymbols) > 0) {
                                mixError = true;
                                break;
                            }
                            if (!colorSymbols.contains(c[i])) {
                                colorSymbols.insert(c[i]);
                            } else {
                                repeated = true;
                            }
                            break;
                        case 'x':
                        case 'y':
                        case 'z':
                            if (std::ssize(colorSymbols) > 0 || std::ssize(textureSymbols) > 0) {
                                mixError = true;
                                break;
                            }
                            if (!positionSymbols.contains(c[i])) {
                                positionSymbols.insert(c[i]);
                            } else {
                                repeated = true;
                            }
                            break;
                        case 's':
                        case 't':
                        case 'p':
                            if (std::ssize(colorSymbols) > 0 || std::ssize(positionSymbols) > 0) {
                                mixError = true;
                                break;
                            }
                            if (!textureSymbols.contains(c[i])) {
                                textureSymbols.insert(c[i]);
                            } else {
                                repeated = true;
                            }
                            break;
                        default:
                            ok = false;
                            break;
                        }
                    }

                } break;
                case TYPE_BVEC4:
                case TYPE_IVEC4:
                case TYPE_UVEC4:
                case TYPE_VEC4: {
                    int l = ident.length();
                    if (l == 1) {
                        memberType = DataType(dt - 3);
                    } else if (l == 2) {
                        memberType = DataType(dt - 2);
                    } else if (l == 3) {
                        memberType = DataType(dt - 1);
                    } else if (l == 4) {
                        memberType = dt;
                    } else {
                        ok = false;
                        break;
                    }

                    const char *c = ident.data();
                    for (int i = 0; i < l; i++) {
                        switch (c[i]) {
                        case 'r':
                        case 'g':
                        case 'b':
                        case 'a':
                            if (std::ssize(positionSymbols) > 0 || std::ssize(textureSymbols) > 0) {
                                mixError = true;
                                break;
                            }
                            if (!colorSymbols.contains(c[i])) {
                                colorSymbols.insert(c[i]);
                            } else {
                                repeated = true;
                            }
                            break;
                        case 'x':
                        case 'y':
                        case 'z':
                        case 'w':
                            if (std::ssize(colorSymbols) > 0 || std::ssize(textureSymbols) > 0) {
                                mixError = true;
                                break;
                            }
                            if (!positionSymbols.contains(c[i])) {
                                positionSymbols.insert(c[i]);
                            } else {
                                repeated = true;
                            }
                            break;
                        case 's':
                        case 't':
                        case 'p':
                        case 'q':
                            if (std::ssize(colorSymbols) > 0 || std::ssize(positionSymbols) > 0) {
                                mixError = true;
                                break;
                            }
                            if (!textureSymbols.contains(c[i])) {
                                textureSymbols.insert(c[i]);
                            } else {
                                repeated = true;
                            }
                            break;
                        default:
                            ok = false;
                            break;
                        }
                    }

                } break;

                default: {
                    ok = false;
                }
                }

                if (mixError) {
                    SetError(std::format(
                        "Cannot combine symbols from different sets in expression '.{}'.", ident));
                    return nullptr;
                }

                if (!ok) {
                    SetError(std::format("Invalid member for '{}' expression: '.{}'.",
                                         (dt == TYPE_STRUCT ? st : GetDatatypeName(dt)), ident));
                    return nullptr;
                }

                MemberNode *mn = AllocNode<MemberNode>();
                mn->basetype = dt;
                mn->basetypeConst = isConst;
                mn->datatype = memberType;
                mn->baseStructName = st;
                mn->structName = memberStructName;
                mn->arraySize = arraySize;
                mn->name = ident;
                mn->owner = expr;
                mn->hasSwizzlingDuplicates = repeated;

                if (arraySize > 0) {
                    TkPos prevPos = GetTkpos();
                    tk = GetToken();
                    if (tk.type == TK_OP_ASSIGN) {
                        if (m_LastType == IDENTIFIER_CONSTANT) {
                            SetError("Constants cannot be modified.");
                            return nullptr;
                        }
                        Node *assignExpression = ParseArrayConstructor(
                            block, functionInfo, memberType, memberStructName, arraySize);
                        if (!assignExpression) {
                            return nullptr;
                        }
                        mn->assignExpression = assignExpression;
                    } else if (tk.type == TK_PERIOD) {
                        m_CompletionClass = TAG_ARRAY;
                        if (block != nullptr) {
                            block->blockTag = SubClassTag::TAG_ARRAY;
                        }
                        mn->callExpression = ParseAndReduceExpression(block, functionInfo);
                        if (block != nullptr) {
                            block->blockTag = SubClassTag::TAG_GLOBAL;
                        }
                        if (!mn->callExpression) {
                            return nullptr;
                        }
                    } else if (tk.type == TK_BRACKET_OPEN) {
                        Node *indexExpression = ParseAndReduceExpression(block, functionInfo);
                        if (!indexExpression) {
                            return nullptr;
                        }

                        if (indexExpression->GetArraySize() != 0 ||
                            (indexExpression->GetDatatype() != TYPE_INT &&
                             indexExpression->GetDatatype() != TYPE_UINT)) {
                            SetError("Only integer expressions are allowed for indexing.");
                            return nullptr;
                        }

                        if (indexExpression->type == Node::NODE_TYPE_CONSTANT) {
                            ConstantNode *cnode = static_cast<ConstantNode *>(indexExpression);
                            if (cnode) {
                                if (!cnode->values.empty()) {
                                    int value = cnode->values[0].sint;
                                    if (value < 0 || value >= arraySize) {
                                        SetError(std::format("Index [{}] out of range [{}..{}].",
                                                             value, 0, arraySize - 1));
                                        return nullptr;
                                    }
                                }
                            }
                        }

                        tk = GetToken();
                        if (tk.type != TK_BRACKET_CLOSE) {
                            SetExpectedError("]");
                            return nullptr;
                        }
                        mn->indexExpression = indexExpression;
                    } else {
                        SetTkpos(prevPos);
                    }
                }
                expr = mn;

                m_KeywordCompletionContext = prevKeywordCompletionContext;

                // todo
                // member (period) has priority over any operator
                // creates a subindexing expression in place

                /*} else if (tk.type==TK_BRACKET_OPEN) {
                //todo
                //subindexing has priority over any operator
                //creates a subindexing expression in place

*/
            } else if (tk.type == TK_BRACKET_OPEN) {
                Node *index = ParseAndReduceExpression(block, functionInfo);
                if (!index) {
                    return nullptr;
                }

                if (index->GetArraySize() != 0 ||
                    (index->GetDatatype() != TYPE_INT && index->GetDatatype() != TYPE_UINT)) {
                    SetError("Only integer expressions are allowed for indexing.");
                    return nullptr;
                }

                DataType memberType = TYPE_VOID;
                std::string memberStructName;

                if (expr->GetArraySize() > 0) {
                    if (index->type == Node::NODE_TYPE_CONSTANT) {
                        std::uint32_t indexConstant =
                            static_cast<ConstantNode *>(index)->values[0].uint;
                        if (indexConstant >= (std::uint32_t)expr->GetArraySize()) {
                            SetError(std::format("Index [{}] out of range [{}..{}].", indexConstant,
                                                 0, expr->GetArraySize() - 1));
                            return nullptr;
                        }
                    }
                    memberType = expr->GetDatatype();
                    if (memberType == TYPE_STRUCT) {
                        memberStructName = expr->GetDatatypeName();
                    }
                } else {
                    switch (expr->GetDatatype()) {
                    case TYPE_BVEC2:
                    case TYPE_VEC2:
                    case TYPE_IVEC2:
                    case TYPE_UVEC2:
                    case TYPE_MAT2:
                        if (index->type == Node::NODE_TYPE_CONSTANT) {
                            std::uint32_t indexConstant =
                                static_cast<ConstantNode *>(index)->values[0].uint;
                            if (indexConstant >= 2) {
                                SetError(std::format("Index [{}] out of range [{}..{}].",
                                                     indexConstant, 0, 1));
                                return nullptr;
                            }
                        }

                        switch (expr->GetDatatype()) {
                        case TYPE_BVEC2:
                            memberType = TYPE_BOOL;
                            break;
                        case TYPE_VEC2:
                            memberType = TYPE_FLOAT;
                            break;
                        case TYPE_IVEC2:
                            memberType = TYPE_INT;
                            break;
                        case TYPE_UVEC2:
                            memberType = TYPE_UINT;
                            break;
                        case TYPE_MAT2:
                            memberType = TYPE_VEC2;
                            break;
                        default:
                            break;
                        }

                        break;
                    case TYPE_BVEC3:
                    case TYPE_VEC3:
                    case TYPE_IVEC3:
                    case TYPE_UVEC3:
                    case TYPE_MAT3:
                        if (index->type == Node::NODE_TYPE_CONSTANT) {
                            std::uint32_t indexConstant =
                                static_cast<ConstantNode *>(index)->values[0].uint;
                            if (indexConstant >= 3) {
                                SetError(std::format("Index [{}] out of range [{}..{}].",
                                                     indexConstant, 0, 2));
                                return nullptr;
                            }
                        }

                        switch (expr->GetDatatype()) {
                        case TYPE_BVEC3:
                            memberType = TYPE_BOOL;
                            break;
                        case TYPE_VEC3:
                            memberType = TYPE_FLOAT;
                            break;
                        case TYPE_IVEC3:
                            memberType = TYPE_INT;
                            break;
                        case TYPE_UVEC3:
                            memberType = TYPE_UINT;
                            break;
                        case TYPE_MAT3:
                            memberType = TYPE_VEC3;
                            break;
                        default:
                            break;
                        }
                        break;
                    case TYPE_BVEC4:
                    case TYPE_VEC4:
                    case TYPE_IVEC4:
                    case TYPE_UVEC4:
                    case TYPE_MAT4:
                        if (index->type == Node::NODE_TYPE_CONSTANT) {
                            std::uint32_t indexConstant =
                                static_cast<ConstantNode *>(index)->values[0].uint;
                            if (indexConstant >= 4) {
                                SetError(std::format("Index [{}] out of range [{}..{}].",
                                                     indexConstant, 0, 3));
                                return nullptr;
                            }
                        }

                        switch (expr->GetDatatype()) {
                        case TYPE_BVEC4:
                            memberType = TYPE_BOOL;
                            break;
                        case TYPE_VEC4:
                            memberType = TYPE_FLOAT;
                            break;
                        case TYPE_IVEC4:
                            memberType = TYPE_INT;
                            break;
                        case TYPE_UVEC4:
                            memberType = TYPE_UINT;
                            break;
                        case TYPE_MAT4:
                            memberType = TYPE_VEC4;
                            break;
                        default:
                            break;
                        }
                        break;
                    default: {
                        SetError(std::format("An object of type '{}' can't be indexed.",
                                             (expr->GetDatatype() == TYPE_STRUCT
                                                  ? expr->GetDatatypeName()
                                                  : GetDatatypeName(expr->GetDatatype()))));
                        return nullptr;
                    }
                    }
                }
                OperatorNode *op = AllocNode<OperatorNode>();
                op->op = OP_INDEX;
                op->returnCache = memberType;
                op->structName = memberStructName;
                op->arguments.push_back(expr);
                op->arguments.push_back(index);
                expr = op;

                tk = GetToken();
                if (tk.type != TK_BRACKET_CLOSE) {
                    SetExpectedError("]");
                    return nullptr;
                }

            } else if (tk.type == TK_OP_INCREMENT || tk.type == TK_OP_DECREMENT) {
                OperatorNode *op = AllocNode<OperatorNode>();
                op->op = tk.type == TK_OP_DECREMENT ? OP_POST_DECREMENT : OP_POST_INCREMENT;
                op->arguments.push_back(expr);

                if (!ValidateOperator(block, functionInfo, op, &op->returnCache,
                                      &op->returnArraySize)) {
                    SetError("Invalid base type for increment/decrement operator.");
                    return nullptr;
                }

                std::string error;
                if (!ValidateAssign(expr, functionInfo, &error)) {
                    SetError(error);
                    return nullptr;
                }
                expr = op;
            } else {
                SetTkpos(pos2);
                break;
            }
        }

        Expression e;
        e.isOp = false;
        e.node = expr;
        expression.push_back(e);

        pos = GetTkpos();
        tk = GetToken();

        if (previousExpressionInfo != nullptr && tk.type == previousExpressionInfo->ttBreak &&
            !previousExpressionInfo->isLastExpr) {
            break;
        }

        if (IsTokenOperator(tk.type)) {
            Expression o;
            o.isOp = true;

            switch (tk.type) {
            case TK_OP_EQUAL:
                o.op = OP_EQUAL;
                break;
            case TK_OP_NOT_EQUAL:
                o.op = OP_NOT_EQUAL;
                break;
            case TK_OP_LESS:
                o.op = OP_LESS;
                break;
            case TK_OP_LESS_EQUAL:
                o.op = OP_LESS_EQUAL;
                break;
            case TK_OP_GREATER:
                o.op = OP_GREATER;
                break;
            case TK_OP_GREATER_EQUAL:
                o.op = OP_GREATER_EQUAL;
                break;
            case TK_OP_AND:
                o.op = OP_AND;
                break;
            case TK_OP_OR:
                o.op = OP_OR;
                break;
            case TK_OP_ADD:
                o.op = OP_ADD;
                break;
            case TK_OP_SUB:
                o.op = OP_SUB;
                break;
            case TK_OP_MUL:
                o.op = OP_MUL;
                break;
            case TK_OP_DIV:
                o.op = OP_DIV;
                break;
            case TK_OP_MOD:
                o.op = OP_MOD;
                break;
            case TK_OP_SHIFT_LEFT:
                o.op = OP_SHIFT_LEFT;
                break;
            case TK_OP_SHIFT_RIGHT:
                o.op = OP_SHIFT_RIGHT;
                break;
            case TK_OP_ASSIGN:
                o.op = OP_ASSIGN;
                break;
            case TK_OP_ASSIGN_ADD:
                o.op = OP_ASSIGN_ADD;
                break;
            case TK_OP_ASSIGN_SUB:
                o.op = OP_ASSIGN_SUB;
                break;
            case TK_OP_ASSIGN_MUL:
                o.op = OP_ASSIGN_MUL;
                break;
            case TK_OP_ASSIGN_DIV:
                o.op = OP_ASSIGN_DIV;
                break;
            case TK_OP_ASSIGN_MOD:
                o.op = OP_ASSIGN_MOD;
                break;
            case TK_OP_ASSIGN_SHIFT_LEFT:
                o.op = OP_ASSIGN_SHIFT_LEFT;
                break;
            case TK_OP_ASSIGN_SHIFT_RIGHT:
                o.op = OP_ASSIGN_SHIFT_RIGHT;
                break;
            case TK_OP_ASSIGN_BIT_AND:
                o.op = OP_ASSIGN_BIT_AND;
                break;
            case TK_OP_ASSIGN_BIT_OR:
                o.op = OP_ASSIGN_BIT_OR;
                break;
            case TK_OP_ASSIGN_BIT_XOR:
                o.op = OP_ASSIGN_BIT_XOR;
                break;
            case TK_OP_BIT_AND:
                o.op = OP_BIT_AND;
                break;
            case TK_OP_BIT_OR:
                o.op = OP_BIT_OR;
                break;
            case TK_OP_BIT_XOR:
                o.op = OP_BIT_XOR;
                break;
            case TK_QUESTION:
                o.op = OP_SELECT_IF;
                break;
            case TK_COLON:
                o.op = OP_SELECT_ELSE;
                break;
            default: {
                SetError(std::format("Invalid token for the operator: '{}'.", GetTokenText(tk)));
                return nullptr;
            }
            }

            expression.push_back(o);

            if (o.op == OP_SELECT_IF) {
                ExpressionInfo info;
                info.expression = &expression;
                info.ttBreak = TK_COLON;

                expr = ParseAndReduceExpression(block, functionInfo, &info);
                if (!expr) {
                    return nullptr;
                }

                expression.push_back({true, {OP_SELECT_ELSE}});

                if (previousExpressionInfo != nullptr) {
                    info.isLastExpr = previousExpressionInfo->isLastExpr;
                } else {
                    info.isLastExpr = true;
                }

                expr = ParseAndReduceExpression(block, functionInfo, &info);
                if (!expr) {
                    return nullptr;
                }

                break;
            }
        } else {
            SetTkpos(pos); // something else, so rollback and end
            break;
        }
    }

    /* Reduce the set set of expressions and place them in an operator tree, respecting precedence
     */

    while (std::ssize(expression) > 1) {
        int nextOp = -1;
        int minPriority = 0xFFFFF;
        bool isUnary = false;
        bool isTernary = false;

        for (int i = 0; i < std::ssize(expression); i++) {
            if (!expression[i].isOp) {
                continue;
            }

            bool unary = false;
            bool ternary = false;
            Operator op = expression[i].op;

            int priority;
            switch (op) {
            case OP_EQUAL:
                priority = 8;
                break;
            case OP_NOT_EQUAL:
                priority = 8;
                break;
            case OP_LESS:
                priority = 7;
                break;
            case OP_LESS_EQUAL:
                priority = 7;
                break;
            case OP_GREATER:
                priority = 7;
                break;
            case OP_GREATER_EQUAL:
                priority = 7;
                break;
            case OP_AND:
                priority = 12;
                break;
            case OP_OR:
                priority = 14;
                break;
            case OP_NOT:
                priority = 3;
                unary = true;
                break;
            case OP_NEGATE:
                priority = 3;
                unary = true;
                break;
            case OP_ADD:
                priority = 5;
                break;
            case OP_SUB:
                priority = 5;
                break;
            case OP_MUL:
                priority = 4;
                break;
            case OP_DIV:
                priority = 4;
                break;
            case OP_MOD:
                priority = 4;
                break;
            case OP_SHIFT_LEFT:
                priority = 6;
                break;
            case OP_SHIFT_RIGHT:
                priority = 6;
                break;
            case OP_ASSIGN:
                priority = 16;
                break;
            case OP_ASSIGN_ADD:
                priority = 16;
                break;
            case OP_ASSIGN_SUB:
                priority = 16;
                break;
            case OP_ASSIGN_MUL:
                priority = 16;
                break;
            case OP_ASSIGN_DIV:
                priority = 16;
                break;
            case OP_ASSIGN_MOD:
                priority = 16;
                break;
            case OP_ASSIGN_SHIFT_LEFT:
                priority = 16;
                break;
            case OP_ASSIGN_SHIFT_RIGHT:
                priority = 16;
                break;
            case OP_ASSIGN_BIT_AND:
                priority = 16;
                break;
            case OP_ASSIGN_BIT_OR:
                priority = 16;
                break;
            case OP_ASSIGN_BIT_XOR:
                priority = 16;
                break;
            case OP_BIT_AND:
                priority = 9;
                break;
            case OP_BIT_OR:
                priority = 11;
                break;
            case OP_BIT_XOR:
                priority = 10;
                break;
            case OP_BIT_INVERT:
                priority = 3;
                unary = true;
                break;
            case OP_INCREMENT:
                priority = 3;
                unary = true;
                break;
            case OP_DECREMENT:
                priority = 3;
                unary = true;
                break;
            case OP_SELECT_IF:
                priority = 15;
                ternary = true;
                break;
            case OP_SELECT_ELSE:
                priority = 15;
                ternary = true;
                break;

            default:
                RUNIC_SHADER_FAIL_V(nullptr); // unexpected operator
            }

            if (m_CheckWarnings && HAS_WARNING(ShaderWarning::FLOAT_COMPARISON_FLAG) &&
                (op == OP_EQUAL || op == OP_NOT_EQUAL) &&
                (!expression[i - 1].isOp && !expression[i + 1].isOp) &&
                (expression[i - 1].node->GetDatatype() == TYPE_FLOAT &&
                 expression[i + 1].node->GetDatatype() == TYPE_FLOAT)) {
                AddLineWarning(ShaderWarning::FLOAT_COMPARISON);
            }

            if (priority < minPriority) {
                // < is used for left to right (default)
                // <= is used for right to left
                nextOp = i;
                minPriority = priority;
                isUnary = unary;
                isTernary = ternary;
            }
        }

        RUNIC_SHADER_FAIL_COND_V(nextOp == -1, nullptr);

        // ShaderStatus::Ok! create operator..
        if (isUnary) {
            int exprPos = nextOp;
            while (expression[exprPos].isOp) {
                exprPos++;
                if (exprPos == std::ssize(expression)) {
                    // can happen..
                    SetError("Unexpected end of expression.");
                    return nullptr;
                }
            }

            // consecutively do unary operators
            for (int i = exprPos - 1; i >= nextOp; i--) {
                OperatorNode *op = AllocNode<OperatorNode>();
                op->op = expression[i].op;

                std::string error;
                if ((op->op == OP_INCREMENT || op->op == OP_DECREMENT) &&
                    !ValidateAssign(expression[i + 1].node, functionInfo, &error)) {
                    SetError(error);
                    return nullptr;
                }
                op->arguments.push_back(expression[i + 1].node);

                expression[i].isOp = false;
                expression[i].node = op;

                if (!ValidateOperator(block, functionInfo, op, &op->returnCache,
                                      &op->returnArraySize)) {
                    if (m_ErrorSet) {
                        return nullptr;
                    }

                    std::string at;
                    for (int j = 0; j < std::ssize(op->arguments); j++) {
                        if (j > 0) {
                            at += ", ";
                        }
                        at += GetDatatypeName(op->arguments[j]->GetDatatype());
                        if (!op->arguments[j]->IsIndexed() &&
                            op->arguments[j]->GetArraySize() > 0) {
                            at += "[";
                            at += std::to_string(op->arguments[j]->GetArraySize());
                            at += "]";
                        }
                    }
                    SetError(std::format("Invalid arguments to unary operator '{}': {}.",
                                         GetOperatorText(op->op), at));
                    return nullptr;
                }
                expression[i].node = ReduceExpression(block, expression[i].node);
                expression.erase(expression.begin() + (i + 1));
            }

        } else if (isTernary) {
            if (nextOp < 1 || nextOp >= (std::ssize(expression) - 1)) {
                SetParsingError();
                RUNIC_SHADER_FAIL_V(nullptr);
            }

            if (nextOp + 2 >= std::ssize(expression) || !expression[nextOp + 2].isOp ||
                expression[nextOp + 2].op != OP_SELECT_ELSE) {
                SetError("Missing matching ':' for select operator.");
                return nullptr;
            }

            OperatorNode *op = AllocNode<OperatorNode>();
            op->op = expression[nextOp].op;
            op->arguments.push_back(expression[nextOp - 1].node);
            op->arguments.push_back(expression[nextOp + 1].node);
            op->arguments.push_back(expression[nextOp + 3].node);

            expression[nextOp - 1].isOp = false;
            expression[nextOp - 1].node = op;
            if (!ValidateOperator(block, functionInfo, op, &op->returnCache, &op->returnArraySize,
                                  &op->structName)) {
                if (m_ErrorSet) {
                    return nullptr;
                }

                std::string at;
                for (int i = 0; i < std::ssize(op->arguments); i++) {
                    if (i > 0) {
                        at += ", ";
                    }
                    DataType dt = op->arguments[i]->GetDatatype();
                    if (dt == TYPE_STRUCT) {
                        at += op->arguments[i]->GetDatatypeName();
                    } else {
                        at += GetDatatypeName(dt);
                    }
                    if (!op->arguments[i]->IsIndexed() && op->arguments[i]->GetArraySize() > 0) {
                        at += "[";
                        at += std::to_string(op->arguments[i]->GetArraySize());
                        at += "]";
                    }
                }
                SetError(std::format("Invalid argument to ternary operator: '{}'.", at));
                return nullptr;
            }

            for (int i = 0; i < 4; i++) {
                expression.erase(expression.begin() + (nextOp));
            }

        } else {
            if (nextOp < 1 || nextOp >= (std::ssize(expression) - 1)) {
                SetParsingError();
                RUNIC_SHADER_FAIL_V(nullptr);
            }

            OperatorNode *op = AllocNode<OperatorNode>();
            op->op = expression[nextOp].op;

            if (expression[nextOp - 1].isOp) {
                SetParsingError();
                RUNIC_SHADER_FAIL_V(nullptr);
            }

            if (IsOperatorAssign(op->op)) {
                if (block && expression[nextOp - 1].node->type == Node::NODE_TYPE_VARIABLE) {
                    VariableNode *vn = static_cast<VariableNode *>(expression[nextOp - 1].node);
                    block->useOpEval = vn->isConst;
                }

                std::string assignMessage;
                if (!ValidateAssign(expression[nextOp - 1].node, functionInfo, &assignMessage)) {
                    SetError(assignMessage);
                    return nullptr;
                }
            }

            if (expression[nextOp + 1].isOp) {
                // this is not invalid and can really appear
                // but it becomes invalid anyway because no binary op
                // can be followed by a unary op in a valid combination,
                // due to how precedence works, unaries will always disappear first

                SetParsingError();
            }

            op->arguments.push_back(expression[nextOp - 1].node); // expression goes as left
            op->arguments.push_back(expression[nextOp + 1].node); // next expression goes as right
            expression[nextOp - 1].node = op;

            // replace all 3 nodes by this operator and make it an expression

            if (!ValidateOperator(block, functionInfo, op, &op->returnCache,
                                  &op->returnArraySize)) {
                if (m_ErrorSet) {
                    return nullptr;
                }

                std::string at;
                for (int i = 0; i < std::ssize(op->arguments); i++) {
                    if (i > 0) {
                        at += ", ";
                    }
                    if (op->arguments[i]->GetDatatype() == TYPE_STRUCT) {
                        at += op->arguments[i]->GetDatatypeName();
                    } else {
                        at += GetDatatypeName(op->arguments[i]->GetDatatype());
                    }
                    if (!op->arguments[i]->IsIndexed() && op->arguments[i]->GetArraySize() > 0) {
                        at += "[";
                        at += std::to_string(op->arguments[i]->GetArraySize());
                        at += "]";
                    }
                }
                SetError(std::format("Invalid arguments to operator '{}': '{}'.",
                                     GetOperatorText(op->op), at));
                return nullptr;
            }

            expression.erase(expression.begin() + (nextOp));
            expression.erase(expression.begin() + (nextOp));
        }
    }

    if (block) {
        block->useOpEval = true;
    }

    if (previousExpressionInfo != nullptr) {
        previousExpressionInfo->expression->push_back(expression[0]);
    }

    return expression[0].node;
}

ShaderLanguage::Node *ShaderLanguage::ReduceExpression(BlockNode *block,
                                                       ShaderLanguage::Node *node) {
    if (node->type != Node::NODE_TYPE_OPERATOR) {
        return node;
    }

    // for now only reduce simple constructors
    OperatorNode *op = static_cast<OperatorNode *>(node);

    if (op->op == OP_CONSTRUCT) {
        RUNIC_SHADER_FAIL_COND_V(op->arguments[0]->type != Node::NODE_TYPE_VARIABLE, node);

        DataType type = op->GetDatatype();
        DataType base = GetScalarType(type);
        int cardinality = GetCardinality(type);

        std::vector<Scalar> values;

        for (int i = 1; i < std::ssize(op->arguments); i++) {
            op->arguments[i] = ReduceExpression(block, op->arguments[i]);
            if (op->arguments[i]->type == Node::NODE_TYPE_CONSTANT) {
                ConstantNode *cn = static_cast<ConstantNode *>(op->arguments[i]);

                if (GetScalarType(cn->datatype) == base) {
                    for (int j = 0; j < std::ssize(cn->values); j++) {
                        values.push_back(cn->values[j]);
                    }
                } else if (GetScalarType(cn->datatype) == cn->datatype) {
                    Scalar v;
                    if (!ConvertConstant(cn, base, &v)) {
                        return node;
                    }
                    values.push_back(v);
                } else {
                    return node;
                }

            } else {
                return node;
            }
        }

        if (std::ssize(values) == 1) {
            if (type >= TYPE_MAT2 && type <= TYPE_MAT4) {
                Scalar value = values[0];
                Scalar zero;
                zero.real = 0.0f;
                int size = 2 + (type - TYPE_MAT2);

                values.clear();
                for (int i = 0; i < size; i++) {
                    for (int j = 0; j < size; j++) {
                        values.push_back(i == j ? value : zero);
                    }
                }
            } else {
                Scalar value = values[0];
                for (int i = 1; i < cardinality; i++) {
                    values.push_back(value);
                }
            }
        } else if (std::ssize(values) != cardinality) {
            RUNIC_SHADER_PRINT_ERROR(
                "Failed to reduce expression, values and cardinality mismatch.");
            return node;
        }

        ConstantNode *cn = AllocNode<ConstantNode>();
        cn->datatype = op->GetDatatype();
        cn->values = values;
        return cn;
    } else if (op->op == OP_NEGATE) {
        op->arguments[0] = ReduceExpression(block, op->arguments[0]);
        if (op->arguments[0]->type == Node::NODE_TYPE_CONSTANT) {
            ConstantNode *cn = static_cast<ConstantNode *>(op->arguments[0]);

            DataType base = GetScalarType(cn->datatype);

            std::vector<Scalar> values;

            for (int i = 0; i < std::ssize(cn->values); i++) {
                Scalar nv;
                switch (base) {
                case TYPE_BOOL: {
                    nv.boolean = !cn->values[i].boolean;
                } break;
                case TYPE_INT: {
                    nv.sint = -cn->values[i].sint;
                } break;
                case TYPE_UINT: {
                    // Intentionally wrap the unsigned int value, because GLSL does.
                    nv.uint = 0 - cn->values[i].uint;
                } break;
                case TYPE_FLOAT: {
                    nv.real = -cn->values[i].real;
                } break;
                default: {
                }
                }

                values.push_back(nv);
            }

            cn->values = values;
            return cn;
        }
    }

    return node;
}

ShaderLanguage::Node *
ShaderLanguage::ParseAndReduceExpression(BlockNode *block, const FunctionInfo &functionInfo,
                                         const ExpressionInfo *previousExpressionInfo) {
    ShaderLanguage::Node *expr = ParseExpression(block, functionInfo, previousExpressionInfo);
    if (!expr) { // errored
        return nullptr;
    }

    expr = ReduceExpression(block, expr);

    return expr;
}

ShaderStatus ShaderLanguage::ParseBlock(BlockNode *inBlock, const FunctionInfo &functionInfo,
                                        bool justOne, bool canBreak, bool canContinue) {
    while (true) {
        TkPos pos = GetTkpos();
        Token tk = GetToken();
        Token next;

        if (inBlock && inBlock->blockType == BlockNode::BLOCK_TYPE_SWITCH) {
            if (tk.type != TK_CF_CASE && tk.type != TK_CF_DEFAULT &&
                tk.type != TK_CURLY_BRACKET_CLOSE) {
                SetError(std::format("A switch may only contain '{}' and '{}' blocks.", "case",
                                     "default"));
                return ShaderStatus::ParseError;
            }
        }

        bool isStruct = m_Shader->structs.contains(tk.text) &&
                        !(inBlock && FindIdentifier(inBlock, false, functionInfo, tk.text));
        bool isVarInit = false;
        bool isCondition = false;

        if (tk.type == TK_CURLY_BRACKET_CLOSE) { // end of block
            if (justOne) {
                SetExpectedError("}");
                return ShaderStatus::ParseError;
            }

            return ShaderStatus::Ok;

        } else if (tk.type == TK_CONST || IsTokenPrecision(tk.type) ||
                   IsTokenNonvoidDatatype(tk.type) || isStruct) {
            isVarInit = true;

            std::string structName = "";
            if (isStruct) {
                structName = tk.text;
                if (m_CheckWarnings && HAS_WARNING(ShaderWarning::UNUSED_STRUCT_FLAG) &&
                    m_UsedStructs.contains(structName)) {
                    m_UsedStructs[structName].used = true;
                }
            }
            std::uint32_t precisionFlag = CF_PRECISION_MODIFIER;

            m_KeywordCompletionContext = CF_DATATYPE;
            if (!IsTokenPrecision(tk.type)) {
                if (!isStruct) {
                    m_KeywordCompletionContext |= precisionFlag;
                }
            }

            bool isConst = false;

            if (tk.type == TK_CONST) {
                isConst = true;
                tk = GetToken();

                if (!isStruct) {
                    isStruct = m_Shader->structs.contains(tk.text); // check again.
                    structName = tk.text;
                }
            }

            DataPrecision precision = PRECISION_DEFAULT;
            if (IsTokenPrecision(tk.type)) {
                precision = GetTokenPrecision(tk.type);
                tk = GetToken();

                if (!isStruct) {
                    isStruct = m_Shader->structs.contains(tk.text); // check again.
                }

                if (m_KeywordCompletionContext & precisionFlag) {
                    m_KeywordCompletionContext ^= precisionFlag;
                }
            }

            if (isConst && LookupNext(next)) {
                if (IsTokenPrecision(next.type)) {
                    m_KeywordCompletionContext = CF_UNSPECIFIED;
                }
                if (IsTokenDatatype(next.type)) {
                    m_KeywordCompletionContext ^= CF_DATATYPE;
                }
            }

            if (precision != PRECISION_DEFAULT) {
                if (!IsTokenNonvoidDatatype(tk.type)) {
                    SetError("Expected variable type after precision modifier.");
                    return ShaderStatus::ParseError;
                }
            }

            if (!isStruct) {
                if (!IsTokenVariableDatatype(tk.type)) {
                    SetError("Invalid variable type (samplers are not allowed).");
                    return ShaderStatus::ParseError;
                }
            }

            DataType type = isStruct ? TYPE_STRUCT : GetTokenDatatype(tk.type);

            if (precision != PRECISION_DEFAULT &&
                ValidatePrecision(type, precision) != ShaderStatus::Ok) {
                return ShaderStatus::ParseError;
            }

            m_KeywordCompletionContext = CF_UNSPECIFIED;

            int arraySize = 0;
            bool fixedArraySize = false;
            bool first = true;

            VariableDeclarationNode *vdnode = AllocNode<VariableDeclarationNode>();
            vdnode->precision = precision;
            if (isStruct) {
                vdnode->structName = structName;
                vdnode->datatype = TYPE_STRUCT;
            } else {
                vdnode->datatype = type;
            };
            vdnode->isConst = isConst;

            do {
                bool unknownSize = false;
                VariableDeclarationNode::Declaration decl;

                tk = GetToken();

                if (first) {
                    first = false;

                    if (tk.type != TK_IDENTIFIER && tk.type != TK_BRACKET_OPEN) {
                        SetError("Expected an identifier or '[' after type.");
                        return ShaderStatus::ParseError;
                    }

                    if (tk.type == TK_BRACKET_OPEN) {
                        ShaderStatus error =
                            ParseArraySize(inBlock, functionInfo, false, &decl.sizeExpression,
                                           &arraySize, &unknownSize);
                        if (error != ShaderStatus::Ok) {
                            return error;
                        }
                        decl.size = arraySize;

                        fixedArraySize = true;
                        tk = GetToken();
                    }
                }

                if (tk.type != TK_IDENTIFIER) {
                    SetError("Expected an identifier.");
                    return ShaderStatus::ParseError;
                }

                std::string name = tk.text;
                ShaderLanguage::IdentifierType itype;
                if (FindIdentifier(inBlock, true, functionInfo, name,
                                   (ShaderLanguage::DataType *)nullptr, &itype)) {
                    if (itype != IDENTIFIER_FUNCTION) {
                        SetRedefinitionError(std::string(name));
                        return ShaderStatus::ParseError;
                    }
                }
                decl.name = name;

                if (m_CheckWarnings && HAS_WARNING(ShaderWarning::UNUSED_LOCAL_VARIABLE_FLAG) &&
                    inBlock) {
                    FunctionNode *parentFunction = nullptr;
                    {
                        BlockNode *block = inBlock;
                        while (block && !block->parentFunction) {
                            block = block->parentBlock;
                        }
                        parentFunction = block->parentFunction;
                    }
                    if (parentFunction) {
                        std::string funcName = parentFunction->name;

                        if (!m_UsedLocalVars.contains(funcName)) {
                            m_UsedLocalVars.insert_or_assign(funcName,
                                                   std::unordered_map<std::string, Usage>());
                        }

                        m_UsedLocalVars[funcName].insert_or_assign(name, Usage(m_TkLine));
                    }
                }
                m_IsConstDecl = isConst;

                BlockNode::Variable var;
                var.type = type;
                var.precision = precision;
                var.line = m_TkLine;
                var.arraySize = arraySize;
                var.isConst = isConst;
                var.structName = structName;

                tk = GetToken();

                if (tk.type == TK_BRACKET_OPEN) {
                    ShaderStatus error =
                        ParseArraySize(inBlock, functionInfo, false, &decl.sizeExpression,
                                       &var.arraySize, &unknownSize);
                    if (error != ShaderStatus::Ok) {
                        return error;
                    }

                    decl.size = var.arraySize;
                    arraySize = var.arraySize;

                    tk = GetToken();
                }
                if (var.type == DataType::TYPE_BOOL) {
                    m_KeywordCompletionContext = CF_BOOLEAN;
                }
                if (var.arraySize > 0 || unknownSize) {
                    bool fullDef = false;

                    if (tk.type == TK_OP_ASSIGN) {
                        TkPos prevPos = GetTkpos();
                        tk = GetToken();

                        if (tk.type == TK_IDENTIFIER) { // a function call array initialization
                            SetTkpos(prevPos);
                            Node *n = ParseAndReduceExpression(inBlock, functionInfo);

                            if (!n) {
                                SetError("Expected array initializer.");
                                return ShaderStatus::ParseError;
                            } else {
                                if (unknownSize) {
                                    decl.size = n->GetArraySize();
                                    var.arraySize = n->GetArraySize();
                                }

                                if (!CompareDatatypes(var.type, var.structName, var.arraySize,
                                                      n->GetDatatype(), n->GetDatatypeName(),
                                                      n->GetArraySize())) {
                                    return ShaderStatus::ParseError;
                                }

                                decl.singleExpression = true;
                                decl.initializer.push_back(n);
                            }

                            tk = GetToken();
                        } else {
                            if (tk.type != TK_CURLY_BRACKET_OPEN) {
                                if (unknownSize) {
                                    SetExpectedError("{");
                                    return ShaderStatus::ParseError;
                                }

                                fullDef = true;

                                DataPrecision precision2 = PRECISION_DEFAULT;
                                if (IsTokenPrecision(tk.type)) {
                                    precision2 = GetTokenPrecision(tk.type);
                                    tk = GetToken();
                                    if (!IsTokenNonvoidDatatype(tk.type)) {
                                        SetError("Expected data type after precision modifier.");
                                        return ShaderStatus::ParseError;
                                    }
                                }

                                DataType type2;
                                std::string structName2 = "";

                                if (m_Shader->structs.contains(tk.text)) {
                                    type2 = TYPE_STRUCT;
                                    structName2 = tk.text;
                                } else {
                                    if (!IsTokenVariableDatatype(tk.type)) {
                                        SetError("Invalid data type for the array.");
                                        return ShaderStatus::ParseError;
                                    }
                                    type2 = GetTokenDatatype(tk.type);
                                }

                                if (precision2 != PRECISION_DEFAULT &&
                                    ValidatePrecision(type2, precision2) != ShaderStatus::Ok) {
                                    return ShaderStatus::ParseError;
                                }

                                int arraySize2 = 0;

                                tk = GetToken();
                                if (tk.type == TK_BRACKET_OPEN) {
                                    bool isUnknownSize = false;
                                    ShaderStatus error =
                                        ParseArraySize(inBlock, functionInfo, false, nullptr,
                                                       &arraySize2, &isUnknownSize);
                                    if (error != ShaderStatus::Ok) {
                                        return error;
                                    }
                                    if (isUnknownSize) {
                                        arraySize2 = var.arraySize;
                                    }
                                    tk = GetToken();
                                } else {
                                    SetExpectedError("[");
                                    return ShaderStatus::ParseError;
                                }

                                if (precision != precision2 || type != type2 ||
                                    structName != structName2 || var.arraySize != arraySize2) {
                                    std::string from;
                                    if (precision2 != PRECISION_DEFAULT) {
                                        from += GetPrecisionName(precision2);
                                        from += " ";
                                    }
                                    if (type2 == TYPE_STRUCT) {
                                        from += structName2;
                                    } else {
                                        from += GetDatatypeName(type2);
                                    }
                                    from += "[";
                                    from += std::to_string(arraySize2);
                                    from += "]'";

                                    std::string to;
                                    if (precision != PRECISION_DEFAULT) {
                                        to += GetPrecisionName(precision);
                                        to += " ";
                                    }
                                    if (type == TYPE_STRUCT) {
                                        to += structName;
                                    } else {
                                        to += GetDatatypeName(type);
                                    }
                                    to += "[";
                                    to += std::to_string(var.arraySize);
                                    to += "]'";

                                    SetError(
                                        std::format("Cannot convert from '{}' to '{}'.", from, to));
                                    return ShaderStatus::ParseError;
                                }
                            }

                            bool curly = tk.type == TK_CURLY_BRACKET_OPEN;

                            if (unknownSize) {
                                if (!curly) {
                                    SetExpectedError("{");
                                    return ShaderStatus::ParseError;
                                }
                            } else {
                                if (fullDef) {
                                    if (curly) {
                                        SetExpectedError("(");
                                        return ShaderStatus::ParseError;
                                    }
                                }
                            }

                            if (tk.type == TK_PARENTHESIS_OPEN || curly) { // initialization
                                while (true) {
                                    Node *n = ParseAndReduceExpression(inBlock, functionInfo);
                                    if (!n) {
                                        return ShaderStatus::ParseError;
                                    }

                                    if (isConst && n->type == Node::NODE_TYPE_OPERATOR &&
                                        static_cast<OperatorNode *>(n)->op == OP_CALL) {
                                        SetError("Expected a constant expression.");
                                        return ShaderStatus::ParseError;
                                    }

                                    if (!CompareDatatypes(var.type, structName, 0, n->GetDatatype(),
                                                          n->GetDatatypeName(), 0)) {
                                        return ShaderStatus::ParseError;
                                    }

                                    tk = GetToken();
                                    if (tk.type == TK_COMMA) {
                                        decl.initializer.push_back(n);
                                        continue;
                                    } else if (!curly && tk.type == TK_PARENTHESIS_CLOSE) {
                                        decl.initializer.push_back(n);
                                        break;
                                    } else if (curly && tk.type == TK_CURLY_BRACKET_CLOSE) {
                                        decl.initializer.push_back(n);
                                        break;
                                    } else {
                                        if (curly) {
                                            SetExpectedError("}", ",");
                                        } else {
                                            SetExpectedError(")", ",");
                                        }
                                        return ShaderStatus::ParseError;
                                    }
                                }
                                if (unknownSize) {
                                    decl.size = decl.initializer.size();
                                    var.arraySize = decl.initializer.size();
                                } else if (std::ssize(decl.initializer) != var.arraySize) {
                                    SetError(std::format(
                                        "Array size mismatch. Expected {} elements (found {}).",
                                        var.arraySize, decl.initializer.size()));
                                    return ShaderStatus::ParseError;
                                }
                                tk = GetToken();
                            } else {
                                SetExpectedError("(");
                                return ShaderStatus::ParseError;
                            }
                        }
                    } else {
                        if (unknownSize) {
                            SetError("Expected array initialization.");
                            return ShaderStatus::ParseError;
                        }
                        if (isConst) {
                            SetError("Expected initialization of constant.");
                            return ShaderStatus::ParseError;
                        }
                    }

                    arraySize = var.arraySize;
                } else if (tk.type == TK_OP_ASSIGN) {
                    inBlock->useOpEval = isConst;

                    // Variable created with assignment! Must parse an expression.
                    Node *n = ParseAndReduceExpression(inBlock, functionInfo);
                    if (!n) {
                        return ShaderStatus::ParseError;
                    }
                    if (isConst && n->type == Node::NODE_TYPE_OPERATOR &&
                        static_cast<OperatorNode *>(n)->op == OP_CALL) {
                        OperatorNode *op = static_cast<OperatorNode *>(n);
                        for (int i = 1; i < std::ssize(op->arguments); i++) {
                            if (!CheckNodeConstness(op->arguments[i])) {
                                SetError(std::format("Expected constant expression for argument "
                                                     "{} of function call after '='.",
                                                     i - 1));
                                return ShaderStatus::ParseError;
                            }
                        }
                    }

                    if (isConst) {
                        var.values = n->GetValues();
                    }

                    if (!CompareDatatypes(var.type, var.structName, var.arraySize, n->GetDatatype(),
                                          n->GetDatatypeName(), n->GetArraySize())) {
                        return ShaderStatus::ParseError;
                    }

                    decl.initializer.push_back(n);
                    tk = GetToken();
                } else {
                    if (isConst) {
                        SetError("Expected initialization of constant.");
                        return ShaderStatus::ParseError;
                    }
                }

                vdnode->declarations.push_back(decl);
                inBlock->variables[name] = var;
                m_IsConstDecl = false;

                if (!fixedArraySize) {
                    arraySize = 0;
                }

                if (tk.type == TK_SEMICOLON) {
                    break;
                } else if (tk.type != TK_COMMA) {
                    SetExpectedError(",", ";");
                    return ShaderStatus::ParseError;
                }
            } while (tk.type == TK_COMMA); // another variable
            m_KeywordCompletionContext = CF_BLOCK;
            inBlock->statements.push_back(static_cast<Node *>(vdnode));
        } else if (tk.type == TK_CURLY_BRACKET_OPEN) {
            // a sub block, just because..
            BlockNode *block = AllocNode<BlockNode>();
            block->parentBlock = inBlock;
            if (ParseBlock(block, functionInfo, false, canBreak, canContinue) != ShaderStatus::Ok) {
                return ShaderStatus::ParseError;
            }
            inBlock->statements.push_back(block);
        } else if (tk.type == TK_CF_IF) {
            // if () {}
            tk = GetToken();
            if (tk.type != TK_PARENTHESIS_OPEN) {
                SetExpectedAfterError("(", "if");
                return ShaderStatus::ParseError;
            }

            ControlFlowNode *cf = AllocNode<ControlFlowNode>();
            cf->flowOp = FLOW_OP_IF;
            m_KeywordCompletionContext = CF_IF_DECL;
            Node *n = ParseAndReduceExpression(inBlock, functionInfo);
            if (!n) {
                return ShaderStatus::ParseError;
            }
            m_KeywordCompletionContext = CF_BLOCK;

            if (n->GetDatatype() != TYPE_BOOL) {
                SetError("Expected a boolean expression.");
                return ShaderStatus::ParseError;
            }

            tk = GetToken();
            if (tk.type != TK_PARENTHESIS_CLOSE) {
                SetExpectedError(")");
                return ShaderStatus::ParseError;
            }

            BlockNode *block = AllocNode<BlockNode>();
            block->parentBlock = inBlock;
            cf->expressions.push_back(n);
            cf->blocks.push_back(block);
            inBlock->statements.push_back(cf);

            ShaderStatus err = ParseBlock(block, functionInfo, true, canBreak, canContinue);
            if (err != ShaderStatus::Ok) {
                return err;
            }

            pos = GetTkpos();
            tk = GetToken();
            if (tk.type == TK_CF_ELSE) {
                block = AllocNode<BlockNode>();
                block->parentBlock = inBlock;
                cf->blocks.push_back(block);
                err = ParseBlock(block, functionInfo, true, canBreak, canContinue);
                if (err != ShaderStatus::Ok) {
                    return err;
                }
            } else {
                SetTkpos(pos); // rollback
            }
        } else if (tk.type == TK_CF_SWITCH) {
            // switch() {}
            tk = GetToken();
            if (tk.type != TK_PARENTHESIS_OPEN) {
                SetExpectedAfterError("(", "switch");
                return ShaderStatus::ParseError;
            }
            ControlFlowNode *cf = AllocNode<ControlFlowNode>();
            cf->flowOp = FLOW_OP_SWITCH;
            Node *n = ParseAndReduceExpression(inBlock, functionInfo);
            if (!n) {
                return ShaderStatus::ParseError;
            }
            const ShaderLanguage::DataType dataType = n->GetDatatype();
            if (dataType != TYPE_INT && dataType != TYPE_UINT) {
                SetError("Expected an integer or unsigned integer expression.");
                return ShaderStatus::ParseError;
            }
            tk = GetToken();
            if (tk.type != TK_PARENTHESIS_CLOSE) {
                SetExpectedError(")");
                return ShaderStatus::ParseError;
            }
            tk = GetToken();
            if (tk.type != TK_CURLY_BRACKET_OPEN) {
                SetExpectedAfterError("{", "switch");
                return ShaderStatus::ParseError;
            }
            BlockNode *switchBlock = AllocNode<BlockNode>();
            switchBlock->blockType = BlockNode::BLOCK_TYPE_SWITCH;
            switchBlock->parentBlock = inBlock;
            switchBlock->expectedType = dataType;
            cf->expressions.push_back(n);
            cf->blocks.push_back(switchBlock);
            inBlock->statements.push_back(cf);

            pos = GetTkpos();
            tk = GetToken();
            bool hasDefault = false;
            if (tk.type == TK_CF_CASE || tk.type == TK_CF_DEFAULT) {
                if (tk.type == TK_CF_DEFAULT) {
                    hasDefault = true;
                }
                SetTkpos(pos);
            } else {
                SetExpectedError("case", "default");
                return ShaderStatus::ParseError;
            }

            while (true) { // Go-through multiple cases.

                if (ParseBlock(switchBlock, functionInfo, true, true, false) != ShaderStatus::Ok) {
                    return ShaderStatus::ParseError;
                }
                pos = GetTkpos();
                tk = GetToken();
                if (tk.type == TK_CF_CASE) {
                    SetTkpos(pos);
                    continue;
                } else if (tk.type == TK_CF_DEFAULT) {
                    if (hasDefault) {
                        SetError("Default case must be defined only once.");
                        return ShaderStatus::ParseError;
                    }
                    hasDefault = true;
                    SetTkpos(pos);
                    continue;
                } else {
                    break;
                }
            }

        } else if (tk.type == TK_CF_CASE) {
            // case x : break; | return;

            if (inBlock && inBlock->blockType == BlockNode::BLOCK_TYPE_CASE) {
                SetTkpos(pos);
                return ShaderStatus::Ok;
            }

            if (!inBlock || (inBlock->blockType != BlockNode::BLOCK_TYPE_SWITCH)) {
                SetError(std::format("'{}' must be placed within a '{}' block.", "case", "switch"));
                return ShaderStatus::ParseError;
            }

            tk = GetToken();

            int sign = 1;

            if (tk.type == TK_OP_SUB) {
                sign = -1;
                tk = GetToken();
            }

            Node *n = nullptr;

            if (!tk.IsIntegerConstant()) {
                bool correctConstantExpression = false;

                if (tk.type == TK_IDENTIFIER) {
                    DataType dataType;
                    bool isConst;

                    bool found = FindIdentifier(inBlock, false, functionInfo, tk.text, &dataType,
                                                nullptr, &isConst);
                    if (!found) {
                        SetError(std::format("Undefined identifier '{}' in a case label.",
                                             std::string(tk.text)));
                        return ShaderStatus::ParseError;
                    }
                    if (isConst && dataType == inBlock->expectedType) {
                        correctConstantExpression = true;
                    }
                }

                if (!correctConstantExpression) {
                    if (inBlock->expectedType == TYPE_UINT) {
                        SetError("Expected an unsigned integer constant.");
                    } else {
                        SetError("Expected an integer constant.");
                    }
                    return ShaderStatus::ParseError;
                }

                VariableNode *vn = AllocNode<VariableNode>();
                vn->name = tk.text;
                {
                    std::vector<Scalar> v;
                    DataType dataType;

                    FindIdentifier(inBlock, false, functionInfo, vn->name, &dataType, nullptr,
                                   nullptr, nullptr, nullptr, &v);
                    if (dataType == TYPE_INT) {
                        if (inBlock->constants.contains(v[0].sint)) {
                            SetError(std::format("Duplicated case label: {}.", v[0].sint));
                            return ShaderStatus::ParseError;
                        }
                        inBlock->constants.insert(v[0].sint);
                    } else {
                        if (inBlock->constants.contains(v[0].uint)) {
                            SetError(std::format("Duplicated case label: {}.", v[0].uint));
                            return ShaderStatus::ParseError;
                        }
                        inBlock->constants.insert(v[0].uint);
                    }
                }
                n = vn;
            } else {
                ConstantNode *cn = AllocNode<ConstantNode>();
                Scalar v;
                if (inBlock->expectedType == TYPE_UINT) {
                    if (tk.type != TK_UINT_CONSTANT) {
                        SetError("Expected an unsigned integer constant.");
                        return ShaderStatus::ParseError;
                    }
                    v.uint = (std::uint32_t)tk.constant;
                    if (inBlock->constants.contains(v.uint)) {
                        SetError(std::format("Duplicated case label: {}.", v.uint));
                        return ShaderStatus::ParseError;
                    }
                    inBlock->constants.insert(v.uint);
                    cn->datatype = TYPE_UINT;
                } else {
                    if (tk.type != TK_INT_CONSTANT) {
                        SetError("Expected an integer constant.");
                        return ShaderStatus::ParseError;
                    }
                    v.sint = (std::int32_t)tk.constant * sign;
                    if (inBlock->constants.contains(v.sint)) {
                        SetError(std::format("Duplicated case label: {}.", v.sint));
                        return ShaderStatus::ParseError;
                    }
                    inBlock->constants.insert(v.sint);
                    cn->datatype = TYPE_INT;
                }
                cn->values.push_back(v);
                n = cn;
            }

            tk = GetToken();

            if (tk.type != TK_COLON) {
                SetExpectedError(":");
                return ShaderStatus::ParseError;
            }

            ControlFlowNode *cf = AllocNode<ControlFlowNode>();
            cf->flowOp = FLOW_OP_CASE;

            BlockNode *caseBlock = AllocNode<BlockNode>();
            caseBlock->blockType = BlockNode::BLOCK_TYPE_CASE;
            caseBlock->parentBlock = inBlock;
            cf->expressions.push_back(n);
            cf->blocks.push_back(caseBlock);
            inBlock->statements.push_back(cf);

            ShaderStatus err = ParseBlock(caseBlock, functionInfo, false, true, false);
            if (err != ShaderStatus::Ok) {
                return err;
            }

            return ShaderStatus::Ok;

        } else if (tk.type == TK_CF_DEFAULT) {
            if (inBlock && inBlock->blockType == BlockNode::BLOCK_TYPE_CASE) {
                SetTkpos(pos);
                return ShaderStatus::Ok;
            }

            if (!inBlock || (inBlock->blockType != BlockNode::BLOCK_TYPE_SWITCH)) {
                SetError(
                    std::format("'{}' must be placed within a '{}' block.", "default", "switch"));
                return ShaderStatus::ParseError;
            }

            tk = GetToken();

            if (tk.type != TK_COLON) {
                SetExpectedError(":");
                return ShaderStatus::ParseError;
            }

            ControlFlowNode *cf = AllocNode<ControlFlowNode>();
            cf->flowOp = FLOW_OP_DEFAULT;

            BlockNode *defaultBlock = AllocNode<BlockNode>();
            defaultBlock->blockType = BlockNode::BLOCK_TYPE_DEFAULT;
            defaultBlock->parentBlock = inBlock;
            cf->blocks.push_back(defaultBlock);
            inBlock->statements.push_back(cf);

            ShaderStatus err = ParseBlock(defaultBlock, functionInfo, false, true, false);
            if (err != ShaderStatus::Ok) {
                return err;
            }

            return ShaderStatus::Ok;

        } else if (tk.type == TK_CF_DO || tk.type == TK_CF_WHILE) {
            // do {} while()
            // while() {}
            bool isDo = tk.type == TK_CF_DO;

            BlockNode *doBlock = nullptr;
            if (isDo) {
                doBlock = AllocNode<BlockNode>();
                doBlock->parentBlock = inBlock;

                ShaderStatus err = ParseBlock(doBlock, functionInfo, true, true, true);
                if (err != ShaderStatus::Ok) {
                    return err;
                }

                tk = GetToken();
                if (tk.type != TK_CF_WHILE) {
                    SetExpectedAfterError("while", "do");
                    return ShaderStatus::ParseError;
                }
            }
            tk = GetToken();

            if (tk.type != TK_PARENTHESIS_OPEN) {
                SetExpectedAfterError("(", "while");
                return ShaderStatus::ParseError;
            }

            ControlFlowNode *cf = AllocNode<ControlFlowNode>();
            if (isDo) {
                cf->flowOp = FLOW_OP_DO;
            } else {
                cf->flowOp = FLOW_OP_WHILE;
            }
            Node *n = ParseAndReduceExpression(inBlock, functionInfo);
            if (!n) {
                return ShaderStatus::ParseError;
            }

            tk = GetToken();
            if (tk.type != TK_PARENTHESIS_CLOSE) {
                SetExpectedError(")");
                return ShaderStatus::ParseError;
            }
            if (!isDo) {
                BlockNode *block = AllocNode<BlockNode>();
                block->parentBlock = inBlock;
                cf->expressions.push_back(n);
                cf->blocks.push_back(block);
                inBlock->statements.push_back(cf);

                ShaderStatus err = ParseBlock(block, functionInfo, true, true, true);
                if (err != ShaderStatus::Ok) {
                    return err;
                }
            } else {
                cf->expressions.push_back(n);
                cf->blocks.push_back(doBlock);
                inBlock->statements.push_back(cf);

                tk = GetToken();
                if (tk.type != TK_SEMICOLON) {
                    SetExpectedError(";");
                    return ShaderStatus::ParseError;
                }
            }
        } else if (tk.type == TK_CF_FOR) {
            // for() {}
            tk = GetToken();
            if (tk.type != TK_PARENTHESIS_OPEN) {
                SetExpectedAfterError("(", "for");
                return ShaderStatus::ParseError;
            }

            ControlFlowNode *cf = AllocNode<ControlFlowNode>();
            cf->flowOp = FLOW_OP_FOR;

            BlockNode *initBlock = AllocNode<BlockNode>();
            initBlock->blockType = BlockNode::BLOCK_TYPE_FOR_INIT;
            initBlock->parentBlock = inBlock;
            initBlock->singleStatement = true;
            cf->blocks.push_back(initBlock);

            m_KeywordCompletionContext = CF_DATATYPE;
            ShaderStatus err = ParseBlock(initBlock, functionInfo, true, false, false);
            if (err != ShaderStatus::Ok) {
                return err;
            }
            m_KeywordCompletionContext = CF_UNSPECIFIED;

            BlockNode *conditionBlock = AllocNode<BlockNode>();
            conditionBlock->blockType = BlockNode::BLOCK_TYPE_FOR_CONDITION;
            conditionBlock->parentBlock = initBlock;
            conditionBlock->singleStatement = true;
            conditionBlock->useCommaBetweenStatements = true;
            cf->blocks.push_back(conditionBlock);
            err = ParseBlock(conditionBlock, functionInfo, true, false, false);
            if (err != ShaderStatus::Ok) {
                return err;
            }

            BlockNode *expressionBlock = AllocNode<BlockNode>();
            expressionBlock->blockType = BlockNode::BLOCK_TYPE_FOR_EXPRESSION;
            expressionBlock->parentBlock = initBlock;
            expressionBlock->singleStatement = true;
            expressionBlock->useCommaBetweenStatements = true;
            cf->blocks.push_back(expressionBlock);
            err = ParseBlock(expressionBlock, functionInfo, true, false, false);
            if (err != ShaderStatus::Ok) {
                return err;
            }

            BlockNode *block = AllocNode<BlockNode>();
            block->parentBlock = initBlock;
            cf->blocks.push_back(block);
            inBlock->statements.push_back(cf);

            m_KeywordCompletionContext = CF_BLOCK;
            err = ParseBlock(block, functionInfo, true, true, true);
            if (err != ShaderStatus::Ok) {
                return err;
            }

        } else if (tk.type == TK_CF_RETURN) {
            // check return type
            BlockNode *b = inBlock;

            while (b && !b->parentFunction) {
                b = b->parentBlock;
            }

            if (!b) {
                SetParsingError();
                return ShaderStatus::Bug;
            }

            if (b->parentFunction && functionInfo.mainFunction) {
                SetError(std::format("Using '{}' in the '{}' processor function is incorrect.",
                                     "return", b->parentFunction->name));
                return ShaderStatus::ParseError;
            }

            std::string returnStructName = std::string(b->parentFunction->returnStructName);
            std::string arraySizeString;

            if (b->parentFunction->returnArraySize > 0) {
                arraySizeString = "[" + std::to_string(b->parentFunction->returnArraySize) + "]";
            }

            ControlFlowNode *flow = AllocNode<ControlFlowNode>();
            flow->flowOp = FLOW_OP_RETURN;

            pos = GetTkpos();
            tk = GetToken();
            if (tk.type == TK_SEMICOLON) {
                // all is good
                if (b->parentFunction->returnType != TYPE_VOID) {
                    SetError(std::format("Expected '{}' with an expression of type '{}'.", "return",
                                         (!returnStructName.empty()
                                              ? returnStructName
                                              : GetDatatypeName(b->parentFunction->returnType)) +
                                             arraySizeString));
                    return ShaderStatus::ParseError;
                }
            } else {
                if (b->parentFunction->returnType == TYPE_VOID) {
                    SetError(std::format("'{}' function cannot return a value.", "void"));
                    return ShaderStatus::ParseError;
                }

                SetTkpos(pos); // rollback, wants expression

                if (b->parentFunction->returnType == DataType::TYPE_BOOL) {
                    m_KeywordCompletionContext = CF_BOOLEAN;
                }

                Node *expr = ParseAndReduceExpression(inBlock, functionInfo);
                if (!expr) {
                    return ShaderStatus::ParseError;
                }

                if (b->parentFunction->returnType != expr->GetDatatype() ||
                    b->parentFunction->returnArraySize != expr->GetArraySize() ||
                    returnStructName != expr->GetDatatypeName()) {
                    SetError(std::format("Expected return with an expression of type '{}'.",
                                         (!returnStructName.empty()
                                              ? returnStructName
                                              : GetDatatypeName(b->parentFunction->returnType)) +
                                             arraySizeString));
                    return ShaderStatus::ParseError;
                }

                tk = GetToken();
                if (tk.type != TK_SEMICOLON) {
                    SetExpectedAfterError(";", "return");
                    return ShaderStatus::ParseError;
                }

                if (b->parentFunction->returnType == DataType::TYPE_BOOL) {
                    m_KeywordCompletionContext = CF_BLOCK;
                }

                flow->expressions.push_back(expr);
            }

            inBlock->statements.push_back(flow);

            BlockNode *block = inBlock;
            while (block) {
                if (block->blockType == BlockNode::BLOCK_TYPE_CASE ||
                    block->blockType == BlockNode::BLOCK_TYPE_DEFAULT) {
                    return ShaderStatus::Ok;
                }
                block = block->parentBlock;
            }
        } else if (tk.type == TK_CF_DISCARD) {
            if (!m_IsDiscardSupported) {
                SetError(std::format("Use of '{}' is not supported for the '{}' shader type.",
                                     "discard", m_ShaderTypeIdentifier));
                return ShaderStatus::ParseError;
            }

            // check return type
            BlockNode *b = inBlock;
            while (b && !b->parentFunction) {
                b = b->parentBlock;
            }
            if (!b) {
                SetParsingError();
                return ShaderStatus::Bug;
            }

            if (!b->parentFunction->canDiscard) {
                SetError(std::format("'{}' cannot be used within the '{}' processor function.",
                                     "discard", b->parentFunction->name));
                return ShaderStatus::ParseError;
            }

            ControlFlowNode *flow = AllocNode<ControlFlowNode>();
            flow->flowOp = FLOW_OP_DISCARD;

            pos = GetTkpos();
            tk = GetToken();

            m_CallsInfo[b->parentFunction->name].usesRestrictedItems.push_back(
                std::pair<std::string, CallInfo::Item>(
                    "discard", CallInfo::Item(CallInfo::Item::ITEM_TYPE_BUILTIN, pos)));

            if (tk.type != TK_SEMICOLON) {
                SetExpectedAfterError(";", "discard");
                return ShaderStatus::ParseError;
            }

            inBlock->statements.push_back(flow);
        } else if (tk.type == TK_CF_BREAK) {
            if (!canBreak) {
                SetError(std::format("'{}' is not allowed outside of a loop or '{}' statement.",
                                     "break", "switch"));
                return ShaderStatus::ParseError;
            }

            ControlFlowNode *flow = AllocNode<ControlFlowNode>();
            flow->flowOp = FLOW_OP_BREAK;

            pos = GetTkpos();
            tk = GetToken();
            if (tk.type != TK_SEMICOLON) {
                SetExpectedAfterError(";", "break");
                return ShaderStatus::ParseError;
            }

            inBlock->statements.push_back(flow);

            BlockNode *block = inBlock;
            while (block) {
                if (block->blockType == BlockNode::BLOCK_TYPE_CASE ||
                    block->blockType == BlockNode::BLOCK_TYPE_DEFAULT) {
                    return ShaderStatus::Ok;
                }
                block = block->parentBlock;
            }

        } else if (tk.type == TK_CF_CONTINUE) {
            if (!canContinue) {
                SetError(std::format("'{}' is not allowed outside of a loop.", "continue"));
                return ShaderStatus::ParseError;
            }

            ControlFlowNode *flow = AllocNode<ControlFlowNode>();
            flow->flowOp = FLOW_OP_CONTINUE;

            pos = GetTkpos();
            tk = GetToken();
            if (tk.type != TK_SEMICOLON) {
                // all is good
                SetExpectedAfterError(";", "continue");
                return ShaderStatus::ParseError;
            }

            inBlock->statements.push_back(flow);

        } else {
            // nothing else, so expression
            SetTkpos(pos); // rollback
            Node *expr = ParseAndReduceExpression(inBlock, functionInfo);
            if (!expr) {
                return ShaderStatus::ParseError;
            }
            isCondition = expr->GetDatatype() == TYPE_BOOL;

            if (expr->type == Node::NODE_TYPE_OPERATOR) {
                OperatorNode *op = static_cast<OperatorNode *>(expr);
                if (op->op == OP_EMPTY) {
                    isVarInit = true;
                    isCondition = true;
                }
            }

            inBlock->statements.push_back(expr);
            tk = GetToken();

            if (inBlock->blockType == BlockNode::BLOCK_TYPE_FOR_CONDITION) {
                if (tk.type == TK_COMMA) {
                    if (!isCondition) {
                        SetError("The middle expression is expected to have a boolean data type.");
                        return ShaderStatus::ParseError;
                    }
                    tk = Peek();
                    if (tk.type == TK_SEMICOLON) {
                        SetError(
                            std::format("Expected expression, found: '{}'.", GetTokenText(tk)));
                        return ShaderStatus::ParseError;
                    }
                    continue;
                }
                if (tk.type != TK_SEMICOLON) {
                    SetExpectedError(",", ";");
                    return ShaderStatus::ParseError;
                }
            } else if (inBlock->blockType == BlockNode::BLOCK_TYPE_FOR_EXPRESSION) {
                if (tk.type == TK_COMMA) {
                    tk = Peek();
                    if (tk.type == TK_PARENTHESIS_CLOSE) {
                        SetError(
                            std::format("Expected expression, found: '{}'.", GetTokenText(tk)));
                        return ShaderStatus::ParseError;
                    }
                    continue;
                }
                if (tk.type != TK_PARENTHESIS_CLOSE) {
                    SetExpectedError(",", ")");
                    return ShaderStatus::ParseError;
                }
            } else if (tk.type != TK_SEMICOLON) {
                SetExpectedError(";");
                return ShaderStatus::ParseError;
            }
        }

        if (inBlock) {
            if (inBlock->blockType == BlockNode::BLOCK_TYPE_FOR_INIT && !isVarInit) {
                SetError("The left expression is expected to be a variable declaration.");
                return ShaderStatus::ParseError;
            }
            if (inBlock->blockType == BlockNode::BLOCK_TYPE_FOR_CONDITION && !isCondition) {
                SetError("The middle expression is expected to have a boolean data type.");
                return ShaderStatus::ParseError;
            }
        }

        if (justOne) {
            break;
        }
    }

    return ShaderStatus::Ok;
}

std::string
ShaderLanguage::GetShaderTypeList(const std::unordered_set<std::string> &shaderTypes) const {
    // Return a list of shader types as an human-readable string
    std::string validTypes;
    for (const std::string &E : shaderTypes) {
        if (!validTypes.empty()) {
            validTypes += ", ";
        }

        validTypes += "'" + E + "'";
    }

    return validTypes;
}

std::string ShaderLanguage::GetQualifierStr(ArgumentQualifier qualifier) const {
    switch (qualifier) {
    case ArgumentQualifier::ARGUMENT_QUALIFIER_IN:
        return "in";
    case ArgumentQualifier::ARGUMENT_QUALIFIER_OUT:
        return "out";
    case ArgumentQualifier::ARGUMENT_QUALIFIER_INOUT:
        return "inout";
    }
    return "";
}

ShaderStatus ShaderLanguage::ValidatePrecision(DataType type,
                                               [[maybe_unused]] DataPrecision precision) {
    switch (type) {
    case TYPE_STRUCT: {
        SetError("The precision modifier cannot be used on structs.");
        return ShaderStatus::Failed;
    } break;
    case TYPE_BOOL:
    case TYPE_BVEC2:
    case TYPE_BVEC3:
    case TYPE_BVEC4: {
        SetError("The precision modifier cannot be used on boolean types.");
        return ShaderStatus::Failed;
    } break;
    default:
        break;
    }
    return ShaderStatus::Ok;
}

bool ShaderLanguage::ParseNumericConstantExpression(const FunctionInfo &functionInfo,
                                                    float &outConstant) {
    ShaderLanguage::Node *expr = ParseAndReduceExpression(nullptr, functionInfo);
    if (expr == nullptr) {
        return false;
    }

    std::vector<Scalar> values;
    if (expr->type == Node::NODE_TYPE_VARIABLE) {
        FindIdentifier(nullptr, false, functionInfo, static_cast<VariableNode *>(expr)->name,
                       nullptr, nullptr, nullptr, nullptr, nullptr, &values);
    } else {
        values = expr->GetValues();
    }

    if (values.empty()) {
        return false; // To prevent possible crash.
    }

    switch (expr->GetDatatype()) {
    case TYPE_FLOAT:
        outConstant = values[0].real;
        break;
    case TYPE_INT:
        outConstant = static_cast<float>(values[0].sint);
        break;
    case TYPE_UINT:
        outConstant = static_cast<float>(values[0].uint);
        break;
    default:
        return false;
    }

    return true;
}

ShaderStatus
ShaderLanguage::ParseShader(const std::unordered_map<std::string, FunctionInfo> &functions,
                            const std::vector<ModeInfo> &renderModes,
                            const std::vector<ModeInfo> &stencilModes,
                            const std::unordered_set<std::string> &shaderTypes) {
    Token tk;
    TkPos prevPos;
    Token next;

    if (!m_IsShaderInc) {
        m_KeywordCompletionContext = CF_SHADER_TYPE;
        tk = GetToken();

        if (tk.type != TK_SHADER_TYPE) {
            SetError(std::format("Expected '{}' at the beginning of shader. Valid types are: {}.",
                                 "shader_type", GetShaderTypeList(shaderTypes)));
            return ShaderStatus::ParseError;
        }
        m_KeywordCompletionContext = CF_UNSPECIFIED;

        GetCompletableIdentifier(nullptr, COMPLETION_SHADER_TYPE, m_ShaderTypeIdentifier);
        if (m_ShaderTypeIdentifier == std::string()) {
            SetError(std::format("Expected an identifier after '{}', indicating the type of "
                                 "shader. Valid types are: {}.",
                                 "shader_type", GetShaderTypeList(shaderTypes)));
            return ShaderStatus::ParseError;
        }
        if (!shaderTypes.contains(m_ShaderTypeIdentifier)) {
            SetError(std::format("Invalid shader type. Valid types are: {}",
                                 GetShaderTypeList(shaderTypes)));
            return ShaderStatus::ParseError;
        }
        prevPos = GetTkpos();
        tk = GetToken();

        if (tk.type != TK_SEMICOLON) {
            SetTkpos(prevPos);
            SetExpectedAfterError(";", "shader_type " + std::string(m_ShaderTypeIdentifier));
            return ShaderStatus::ParseError;
        }
    }

    m_KeywordCompletionContext = CF_GLOBAL_SPACE;
    tk = GetToken();

    int textureUniforms = 0;
    int textureBinding = 0;
    int uniforms = 0;
    int instanceIndex = 0;
    int propIndex = 0;
    std::uint64_t uniformBufferSize = 0;
    std::uint64_t maxUniformBufferSize = 65536;
    int uniformBufferExceededLine = -1;
    bool checkDeviceLimitWarnings =
        m_CheckWarnings && HAS_WARNING(ShaderWarning::DEVICE_LIMIT_EXCEEDED_FLAG);
    ShaderNode::Uniform::Scope uniformScope = ShaderNode::Uniform::SCOPE_LOCAL;

    m_Stages = &functions;

    m_IsDiscardSupported = m_ShaderTypeIdentifier == "canvas_item" ||
                           m_ShaderTypeIdentifier == "spatial" ||
                           m_ShaderTypeIdentifier == std::string();
    m_IsSupportedFragOnlyFuncs = m_IsDiscardSupported || m_ShaderTypeIdentifier == "sky" ||
                                 m_ShaderTypeIdentifier == std::string();

    const FunctionInfo &constants =
        functions.contains(kConstantsFunction) ? functions.at(kConstantsFunction) : FunctionInfo();

    std::unordered_map<std::string, std::string> definedRenderModes;
    std::unordered_map<std::string, std::string> definedStencilModes;

    while (tk.type != TK_EOF) {
        switch (tk.type) {
        case TK_RENDER_MODE: {
            m_KeywordCompletionContext = CF_UNSPECIFIED;
            while (true) {
                ShaderStatus error = ParseShaderMode(false, renderModes, definedRenderModes);
                if (error != ShaderStatus::Ok) {
                    return error;
                }

                tk = GetToken();

                if (tk.type == TK_COMMA) {
                    // All good, do nothing.
                } else if (tk.type == TK_SEMICOLON) {
                    break; // Done.
                } else {
                    SetError(std::format("Unexpected token: '{}'.", GetTokenText(tk)));
                    return ShaderStatus::ParseError;
                }
            }
            m_KeywordCompletionContext = CF_GLOBAL_SPACE;
        } break;
        case TK_STENCIL_MODE: {
            m_KeywordCompletionContext = CF_UNSPECIFIED;
            while (true) {
                TkPos pos = GetTkpos();
                tk = GetToken();

                if (tk.IsIntegerConstant()) {
                    const int referenceValue = static_cast<int>(tk.constant);

                    if (m_Shader->stencilReference != -1) {
                        SetError(std::format("Duplicated stencil mode reference value: '{}'.",
                                             referenceValue));
                        return ShaderStatus::ParseError;
                    }

                    if (referenceValue < 0) {
                        SetError(
                            std::format("Stencil mode reference value cannot be negative: '{}'.",
                                        referenceValue));
                        return ShaderStatus::ParseError;
                    }

                    if (referenceValue > 255) {
                        SetError(std::format(
                            "Stencil mode reference value cannot be greater than 255: '{}'.",
                            referenceValue));
                        return ShaderStatus::ParseError;
                    }

                    m_Shader->stencilReference = referenceValue;
                } else {
                    SetTkpos(pos);

                    ShaderStatus error = ParseShaderMode(true, stencilModes, definedStencilModes);
                    if (error != ShaderStatus::Ok) {
                        return error;
                    }
                }

                tk = GetToken();

                if (tk.type == TK_COMMA) {
                    // all good, do nothing
                } else if (tk.type == TK_SEMICOLON) {
                    break; // done
                } else {
                    SetError(std::format("Unexpected token: '{}'.", GetTokenText(tk)));
                    return ShaderStatus::ParseError;
                }
            }
            m_KeywordCompletionContext = CF_GLOBAL_SPACE;
        } break;
        case TK_STRUCT: {
            ShaderNode::Struct st;
            DataType type;
            m_KeywordCompletionContext = CF_UNSPECIFIED;
            tk = GetToken();
            if (tk.type == TK_IDENTIFIER) {
                st.name = tk.text;
                if (m_Shader->functions.contains(st.name) || m_Shader->constants.contains(st.name) ||
                    m_Shader->structs.contains(st.name)) {
                    SetRedefinitionError(std::string(st.name));
                    return ShaderStatus::ParseError;
                }
                tk = GetToken();
                if (tk.type != TK_CURLY_BRACKET_OPEN) {
                    SetExpectedError("{");
                    return ShaderStatus::ParseError;
                }
            } else {
                SetError("Expected a struct identifier.");
                return ShaderStatus::ParseError;
            }

            StructNode *stNode = AllocNode<StructNode>();
            st.shaderStruct = stNode;

            int memberCount = 0;
            std::unordered_set<std::string> memberNames;

            while (true) { // variables list
                m_KeywordCompletionContext = CF_DATATYPE | CF_PRECISION_MODIFIER;

                tk = GetToken();
                if (tk.type == TK_CURLY_BRACKET_CLOSE) {
                    break;
                }
                std::string structName = "";
                bool structDt = false;
                DataPrecision precision = PRECISION_DEFAULT;

                if (tk.type == TK_STRUCT) {
                    SetError("Nested structs are not allowed.");
                    return ShaderStatus::ParseError;
                }

                if (IsTokenPrecision(tk.type)) {
                    precision = GetTokenPrecision(tk.type);
                    tk = GetToken();
                    m_KeywordCompletionContext ^= CF_PRECISION_MODIFIER;
                }

                if (m_Shader->structs.contains(tk.text)) {
                    structName = tk.text;
                    if (m_CheckWarnings && HAS_WARNING(ShaderWarning::UNUSED_STRUCT_FLAG) &&
                        m_UsedStructs.contains(structName)) {
                        m_UsedStructs[structName].used = true;
                    }
                    structDt = true;
                }

                if (!IsTokenDatatype(tk.type) && !structDt) {
                    SetError("Expected data type.");
                    return ShaderStatus::ParseError;
                } else {
                    type = structDt ? TYPE_STRUCT : GetTokenDatatype(tk.type);

                    if (precision != PRECISION_DEFAULT &&
                        ValidatePrecision(type, precision) != ShaderStatus::Ok) {
                        return ShaderStatus::ParseError;
                    }

                    if (type == TYPE_VOID || IsSamplerType(type)) {
                        SetError(std::format("A '{}' data type is not allowed here.",
                                             GetDatatypeName(type)));
                        return ShaderStatus::ParseError;
                    }
                    m_KeywordCompletionContext = CF_UNSPECIFIED;

                    bool first = true;
                    bool fixedArraySize = false;
                    int arraySize = 0;

                    do {
                        tk = GetToken();

                        if (first) {
                            first = false;

                            if (tk.type != TK_IDENTIFIER && tk.type != TK_BRACKET_OPEN) {
                                SetError("Expected an identifier or '['.");
                                return ShaderStatus::ParseError;
                            }

                            if (tk.type == TK_BRACKET_OPEN) {
                                ShaderStatus error = ParseArraySize(nullptr, constants, true,
                                                                    nullptr, &arraySize, nullptr);
                                if (error != ShaderStatus::Ok) {
                                    return error;
                                }
                                fixedArraySize = true;
                                tk = GetToken();
                            }
                        }

                        if (tk.type != TK_IDENTIFIER) {
                            SetError("Expected an identifier.");
                            return ShaderStatus::ParseError;
                        }

                        MemberNode *member = AllocNode<MemberNode>();
                        member->precision = precision;
                        member->datatype = type;
                        member->structName = structName;
                        member->name = tk.text;
                        member->arraySize = arraySize;

                        if (memberNames.contains(member->name)) {
                            SetRedefinitionError(std::string(member->name));
                            return ShaderStatus::ParseError;
                        }
                        memberNames.insert(member->name);
                        tk = GetToken();

                        if (tk.type == TK_BRACKET_OPEN) {
                            ShaderStatus error = ParseArraySize(nullptr, constants, true, nullptr,
                                                                &member->arraySize, nullptr);
                            if (error != ShaderStatus::Ok) {
                                return error;
                            }
                            tk = GetToken();
                        }

                        if (!fixedArraySize) {
                            arraySize = 0;
                        }

                        if (tk.type != TK_SEMICOLON && tk.type != TK_COMMA) {
                            SetExpectedError(",", ";");
                            return ShaderStatus::ParseError;
                        }

                        stNode->members.push_back(member);
                        memberCount++;
                    } while (tk.type == TK_COMMA); // another member
                }
            }
            if (memberCount == 0) {
                SetError("Empty structs are not allowed.");
                return ShaderStatus::ParseError;
            }
            m_KeywordCompletionContext = CF_UNSPECIFIED;

            tk = GetToken();
            if (tk.type != TK_SEMICOLON) {
                SetExpectedError(";");
                return ShaderStatus::ParseError;
            }
            m_KeywordCompletionContext = CF_GLOBAL_SPACE;

            m_Shader->structs[st.name] = st;
            m_Shader->vstructs.push_back(st); // struct's order is important!
            if (m_CheckWarnings && HAS_WARNING(ShaderWarning::UNUSED_STRUCT_FLAG)) {
                m_UsedStructs.insert_or_assign(st.name, Usage(m_TkLine));
            }
        } break;
        case TK_GLOBAL: {
            m_KeywordCompletionContext = CF_UNIFORM_KEYWORD;
            if (LookupNext(next)) {
                if (next.type == TK_UNIFORM) {
                    m_KeywordCompletionContext ^= CF_UNIFORM_KEYWORD;
                }
            }
            tk = GetToken();
            if (tk.type != TK_UNIFORM) {
                SetExpectedAfterError("uniform", "global");
                return ShaderStatus::ParseError;
            }
            uniformScope = ShaderNode::Uniform::SCOPE_GLOBAL;
        };
            [[fallthrough]];
        case TK_INSTANCE: {
            if (tk.type == TK_INSTANCE) {
                m_KeywordCompletionContext = CF_UNIFORM_KEYWORD;
                if (LookupNext(next)) {
                    if (next.type == TK_UNIFORM) {
                        m_KeywordCompletionContext ^= CF_UNIFORM_KEYWORD;
                    }
                }
                if (m_ShaderTypeIdentifier != std::string() &&
                    std::string(m_ShaderTypeIdentifier) != "spatial" &&
                    std::string(m_ShaderTypeIdentifier) != "canvas_item") {
                    SetError(
                        std::format("Uniform instances are not yet implemented for '{}' shaders.",
                                    m_ShaderTypeIdentifier));
                    return ShaderStatus::ParseError;
                }
                if (uniformScope == ShaderNode::Uniform::SCOPE_LOCAL) {
                    tk = GetToken();
                    if (tk.type != TK_UNIFORM) {
                        SetExpectedAfterError("uniform", "instance");
                        return ShaderStatus::ParseError;
                    }
                    uniformScope = ShaderNode::Uniform::SCOPE_INSTANCE;
                }
            }
        };
            [[fallthrough]];
        case TK_UNIFORM:
        case TK_VARYING: {
            bool isUniform = tk.type == TK_UNIFORM;
            m_KeywordCompletionContext = CF_UNSPECIFIED;
            if (!isUniform) {
                if (m_ShaderTypeIdentifier == "particles" || m_ShaderTypeIdentifier == "sky" ||
                    m_ShaderTypeIdentifier == "fog") {
                    SetError(std::format("Varyings cannot be used in '{}' shaders.",
                                         m_ShaderTypeIdentifier));
                    return ShaderStatus::ParseError;
                }
            }
            DataPrecision precision = PRECISION_DEFAULT;
            DataInterpolation interpolation = INTERPOLATION_DEFAULT;
            DataType type;
            std::string name;
            int arraySize = 0;

            tk = GetToken();
            bool tempError = false;
            std::uint32_t datatypeFlag;

            if (!isUniform) {
                datatypeFlag = CF_VARYING_TYPE;
                m_KeywordCompletionContext =
                    CF_INTERPOLATION_QUALIFIER | CF_PRECISION_MODIFIER | datatypeFlag;

                if (LookupNext(next)) {
                    if (IsTokenInterpolation(next.type)) {
                        m_KeywordCompletionContext ^= (CF_INTERPOLATION_QUALIFIER | datatypeFlag);
                    } else if (IsTokenPrecision(next.type)) {
                        m_KeywordCompletionContext ^= (CF_PRECISION_MODIFIER | datatypeFlag);
                    } else if (IsTokenDatatype(next.type)) {
                        m_KeywordCompletionContext ^= datatypeFlag;
                    }
                }
            } else {
                datatypeFlag = CF_UNIFORM_TYPE;
                m_KeywordCompletionContext = CF_PRECISION_MODIFIER | datatypeFlag;

                if (LookupNext(next)) {
                    if (IsTokenPrecision(next.type)) {
                        m_KeywordCompletionContext ^= (CF_PRECISION_MODIFIER | datatypeFlag);
                    } else if (IsTokenDatatype(next.type)) {
                        m_KeywordCompletionContext ^= datatypeFlag;
                    }
                }
            }

            if (IsTokenInterpolation(tk.type)) {
                if (isUniform) {
                    SetError("Interpolation qualifiers are not supported for uniforms.");
                    tempError = true;
                }
                interpolation = GetTokenInterpolation(tk.type);
                tk = GetToken();
                if (m_KeywordCompletionContext & CF_INTERPOLATION_QUALIFIER) {
                    m_KeywordCompletionContext ^= CF_INTERPOLATION_QUALIFIER;
                }
                if (LookupNext(next)) {
                    if (IsTokenPrecision(next.type)) {
                        m_KeywordCompletionContext ^= CF_PRECISION_MODIFIER;
                    } else if (IsTokenDatatype(next.type)) {
                        m_KeywordCompletionContext ^= datatypeFlag;
                    }
                }
                if (tempError) {
                    return ShaderStatus::ParseError;
                }
            }

            if (IsTokenPrecision(tk.type)) {
                precision = GetTokenPrecision(tk.type);
                tk = GetToken();
                if (m_KeywordCompletionContext & CF_INTERPOLATION_QUALIFIER) {
                    m_KeywordCompletionContext ^= CF_INTERPOLATION_QUALIFIER;
                }
                if (m_KeywordCompletionContext & CF_PRECISION_MODIFIER) {
                    m_KeywordCompletionContext ^= CF_PRECISION_MODIFIER;
                }
                if (LookupNext(next)) {
                    if (IsTokenDatatype(next.type)) {
                        m_KeywordCompletionContext = CF_UNSPECIFIED;
                    }
                }
            }

            if (m_Shader->structs.contains(tk.text)) {
                if (isUniform) {
                    SetError(
                        std::format("The '{}' data type is not supported for uniforms.", "struct"));
                    return ShaderStatus::ParseError;
                } else {
                    SetError(std::format("The '{}' data type is not allowed here.", "struct"));
                    return ShaderStatus::ParseError;
                }
            }

            if (!IsTokenDatatype(tk.type)) {
                SetError("Expected data type.");
                return ShaderStatus::ParseError;
            }

            type = GetTokenDatatype(tk.type);

            if (precision != PRECISION_DEFAULT &&
                ValidatePrecision(type, precision) != ShaderStatus::Ok) {
                return ShaderStatus::ParseError;
            }

            if (type == TYPE_VOID) {
                SetError(std::format("The '{}' data type is not allowed here.", "void"));
                return ShaderStatus::ParseError;
            }

            if (!isUniform && interpolation != INTERPOLATION_DEFAULT && type < TYPE_INT) {
                SetError(
                    std::format("Interpolation modifier '{}' cannot be used with boolean types.",
                                GetInterpolationName(interpolation)));
                return ShaderStatus::ParseError;
            }

            if (!isUniform && type > TYPE_MAT4) {
                SetError("Invalid data type for varying.");
                return ShaderStatus::ParseError;
            }

            m_KeywordCompletionContext = CF_UNSPECIFIED;
            tk = GetToken();

            if (tk.type != TK_IDENTIFIER && tk.type != TK_BRACKET_OPEN) {
                SetError("Expected an identifier or '['.");
                return ShaderStatus::ParseError;
            }

            if (tk.type == TK_BRACKET_OPEN) {
                ShaderStatus error =
                    ParseArraySize(nullptr, constants, true, nullptr, &arraySize, nullptr);
                if (error != ShaderStatus::Ok) {
                    return error;
                }
                tk = GetToken();
            }

            if (tk.type != TK_IDENTIFIER) {
                SetError("Expected an identifier.");
                return ShaderStatus::ParseError;
            }

            prevPos = GetTkpos();
            name = tk.text;

            if (FindIdentifier(nullptr, false, constants, name)) {
                SetRedefinitionError(std::string(name));
                return ShaderStatus::ParseError;
            }

            if (HasBuiltin(functions, name)) {
                SetRedefinitionError(std::string(name));
                return ShaderStatus::ParseError;
            }

            if (isUniform) {
                if (uniformScope == ShaderNode::Uniform::SCOPE_GLOBAL &&
                    m_GlobalShaderUniformGetTypeFunc != nullptr) { // Type checking for global uniforms
                                                              // is not allowed outside the editor.
                    // validate global uniform
                    DataType gvtype = m_GlobalShaderUniformGetTypeFunc(name);
                    if (gvtype == TYPE_MAX) {
                        SetError(std::format(
                            "Global uniform '{}' does not exist. Create it in Project Settings.",
                            std::string(name)));
                        return ShaderStatus::ParseError;
                    }

                    if (type != gvtype) {
                        SetError(std::format("Global uniform '{}' must be of type '{}'.",
                                             std::string(name), GetDatatypeName(gvtype)));
                        return ShaderStatus::ParseError;
                    }
                }
                ShaderNode::Uniform uniform;

                uniform.type = type;
                uniform.scope = uniformScope;
                uniform.precision = precision;
                uniform.arraySize = arraySize;
                uniform.group = m_CurrentUniformGroupName;

                tk = GetToken();
                if (tk.type == TK_BRACKET_OPEN) {
                    ShaderStatus error = ParseArraySize(nullptr, constants, true, nullptr,
                                                        &uniform.arraySize, nullptr);
                    if (error != ShaderStatus::Ok) {
                        return error;
                    }
                    tk = GetToken();
                }

                if (IsSamplerType(type)) {
                    if (uniformScope == ShaderNode::Uniform::SCOPE_INSTANCE) {
                        SetError(
                            std::format("The '{}' qualifier is not supported for sampler types.",
                                        "SCOPE_INSTANCE"));
                        return ShaderStatus::ParseError;
                    }
                    uniform.textureOrder = textureUniforms++;
                    uniform.textureBinding = textureBinding;
                    if (uniform.arraySize > 0) {
                        textureBinding += uniform.arraySize;
                    } else {
                        ++textureBinding;
                    }
                    uniform.order = -1;
                    uniform.propOrder = propIndex++;
                } else {
                    if (uniformScope == ShaderNode::Uniform::SCOPE_INSTANCE &&
                        (type == TYPE_MAT2 || type == TYPE_MAT3 || type == TYPE_MAT4)) {
                        SetError(
                            std::format("The '{}' qualifier is not supported for matrix types.",
                                        "SCOPE_INSTANCE"));
                        return ShaderStatus::ParseError;
                    }
                    uniform.textureOrder = -1;
                    if (uniformScope != ShaderNode::Uniform::SCOPE_INSTANCE) {
                        uniform.order = uniforms++;
                        uniform.propOrder = propIndex++;
                        if (checkDeviceLimitWarnings) {
                            if (uniform.arraySize > 0) {
                                int size = GetDatatypeSize(uniform.type) * uniform.arraySize;
                                int m = (16 * uniform.arraySize);
                                if ((size % m) != 0U) {
                                    size += m - (size % m);
                                }
                                uniformBufferSize += size;
                            } else {
                                uniformBufferSize += GetDatatypeSize(uniform.type);
                            }

                            if (uniformBufferExceededLine == -1 &&
                                uniformBufferSize > maxUniformBufferSize) {
                                uniformBufferExceededLine = m_TkLine;
                            }
                        }
                    }
                }

                if (uniform.arraySize > 0) {
                    if (uniformScope == ShaderNode::Uniform::SCOPE_GLOBAL) {
                        SetError(
                            std::format("The '{}' qualifier is not supported for uniform arrays.",
                                        "SCOPE_GLOBAL"));
                        return ShaderStatus::ParseError;
                    }
                    if (uniformScope == ShaderNode::Uniform::SCOPE_INSTANCE) {
                        SetError(
                            std::format("The '{}' qualifier is not supported for uniform arrays.",
                                        "SCOPE_INSTANCE"));
                        return ShaderStatus::ParseError;
                    }
                }

                int customInstanceIndex = -1;

                if (tk.type == TK_COLON) {
                    m_CompletionType = COMPLETION_HINT;
                    m_CompletionBase = type;
                    m_CompletionBaseArray = uniform.arraySize > 0;

                    // hint
                    do {
                        tk = GetToken();
                        m_CompletionLine = tk.line;

                        if (!IsTokenHint(tk.type)) {
                            SetError("Expected valid type hint after ':'.");
                            return ShaderStatus::ParseError;
                        }

                        if (uniform.arraySize > 0) {
                            static std::vector<int> supportedHints = {TK_HINT_SOURCE_COLOR,
                                                                      TK_HINT_COLOR_CONVERSION_DISABLED,
                                                                      TK_REPEAT_DISABLE,
                                                                      TK_REPEAT_ENABLE,
                                                                      TK_FILTER_LINEAR,
                                                                      TK_FILTER_LINEAR_MIPMAP,
                                                                      TK_FILTER_LINEAR_MIPMAP_ANISOTROPIC,
                                                                      TK_FILTER_NEAREST,
                                                                      TK_FILTER_NEAREST_MIPMAP,
                                                                      TK_FILTER_NEAREST_MIPMAP_ANISOTROPIC,
                                                                      TK_HINT_NO_STORAGE,
                                                                      TK_HINT_NO_EDITOR};
                            if (std::ranges::find(supportedHints, tk.type) == supportedHints.end()) {
                                SetError("This hint is not supported for uniform arrays.");
                                return ShaderStatus::ParseError;
                            }
                        }

                        ShaderNode::Uniform::Hint newHint = ShaderNode::Uniform::HINT_NONE;
                        TextureFilter newFilter = FILTER_DEFAULT;
                        TextureRepeat newRepeat = REPEAT_DEFAULT;
                        PropertyUsageFlags unsetPropertyUsage = PROPERTY_USAGE_NONE;

                        switch (tk.type) {
                        case TK_HINT_SOURCE_COLOR: {
                            if (type != TYPE_VEC3 && type != TYPE_VEC4 && !IsSamplerType(type)) {
                                SetError(std::format(
                                    "Source color hint is for '{}', '{}' or sampler types only.",
                                    "vec3", "vec4"));
                                return ShaderStatus::ParseError;
                            }

                            if (IsSamplerType(type)) {
                                if (uniform.useColor) {
                                    SetError(std::format("Duplicated hint: '{}'.", "source_color"));
                                    return ShaderStatus::ParseError;
                                }
                                uniform.useColor = true;
                            } else {
                                newHint = ShaderNode::Uniform::HINT_SOURCE_COLOR;
                            }
                        } break;
                        case TK_HINT_COLOR_CONVERSION_DISABLED: {
                            if (type != TYPE_VEC3 && type != TYPE_VEC4) {
                                SetError(std::format(
                                    "Source color conversion disabled hint is for '{}', '{}'.",
                                    "vec3", "vec4"));
                                return ShaderStatus::ParseError;
                            }
                            if (uniform.hint != ShaderNode::Uniform::HINT_SOURCE_COLOR) {
                                SetError(std::format("Hint '{}' should be preceded by '{}'.",
                                                     "color_conversion_disabled", "source_color"));
                                return ShaderStatus::ParseError;
                            }
                            uniform.hint = ShaderNode::Uniform::HINT_NONE;
                            newHint = ShaderNode::Uniform::HINT_COLOR_CONVERSION_DISABLED;
                        } break;
                        case TK_HINT_DEFAULT_BLACK_TEXTURE: {
                            newHint = ShaderNode::Uniform::HINT_DEFAULT_BLACK;
                        } break;
                        case TK_HINT_DEFAULT_WHITE_TEXTURE: {
                            newHint = ShaderNode::Uniform::HINT_DEFAULT_WHITE;
                        } break;
                        case TK_HINT_DEFAULT_TRANSPARENT_TEXTURE: {
                            newHint = ShaderNode::Uniform::HINT_DEFAULT_TRANSPARENT;
                        } break;
                        case TK_HINT_NORMAL_TEXTURE: {
                            newHint = ShaderNode::Uniform::HINT_NORMAL;
                        } break;
                        case TK_HINT_ROUGHNESS_NORMAL_TEXTURE: {
                            newHint = ShaderNode::Uniform::HINT_ROUGHNESS_NORMAL;
                        } break;
                        case TK_HINT_ROUGHNESS_R: {
                            newHint = ShaderNode::Uniform::HINT_ROUGHNESS_R;
                        } break;
                        case TK_HINT_ROUGHNESS_G: {
                            newHint = ShaderNode::Uniform::HINT_ROUGHNESS_G;
                        } break;
                        case TK_HINT_ROUGHNESS_B: {
                            newHint = ShaderNode::Uniform::HINT_ROUGHNESS_B;
                        } break;
                        case TK_HINT_ROUGHNESS_A: {
                            newHint = ShaderNode::Uniform::HINT_ROUGHNESS_A;
                        } break;
                        case TK_HINT_ROUGHNESS_GRAY: {
                            newHint = ShaderNode::Uniform::HINT_ROUGHNESS_GRAY;
                        } break;
                        case TK_HINT_ANISOTROPY_TEXTURE: {
                            newHint = ShaderNode::Uniform::HINT_ANISOTROPY;
                        } break;
                        case TK_HINT_RANGE: {
                            if (type != TYPE_FLOAT && type != TYPE_INT) {
                                SetError(std::format("Range hint is for '{}' and '{}' only.",
                                                     "float", "int"));
                                return ShaderStatus::ParseError;
                            }

                            tk = GetToken();
                            if (tk.type != TK_PARENTHESIS_OPEN) {
                                SetExpectedAfterError("(", "hint_range");
                                return ShaderStatus::ParseError;
                            }

                            if (!ParseNumericConstantExpression(constants, uniform.hintRange[0])) {
                                SetError("Expected a valid numeric expression.");
                                return ShaderStatus::ParseError;
                            }

                            tk = GetToken();

                            if (tk.type != TK_COMMA) {
                                SetExpectedError(",");
                                return ShaderStatus::ParseError;
                            }

                            if (!ParseNumericConstantExpression(constants, uniform.hintRange[1])) {
                                SetError("Expected a valid numeric expression after ','.");
                                return ShaderStatus::ParseError;
                            }

                            tk = GetToken();

                            if (tk.type == TK_COMMA) {
                                if (!ParseNumericConstantExpression(constants,
                                                                    uniform.hintRange[2])) {
                                    SetError("Expected a valid numeric expression after ','.");
                                    return ShaderStatus::ParseError;
                                }
                                tk = GetToken();
                            } else {
                                if (type == TYPE_INT) {
                                    uniform.hintRange[kHintRangeStep] = kDefaultIntHintStep;
                                } else {
                                    uniform.hintRange[kHintRangeStep] = kDefaultFloatHintStep;
                                }
                            }

                            if (tk.type != TK_PARENTHESIS_CLOSE) {
                                SetExpectedError(")");
                                return ShaderStatus::ParseError;
                            }

                            newHint = ShaderNode::Uniform::HINT_RANGE;
                        } break;
                        case TK_HINT_ENUM: {
                            if (type != TYPE_INT) {
                                SetError(std::format("Enum hint is for '{}' only.", "int"));
                                return ShaderStatus::ParseError;
                            }

                            tk = GetToken();
                            if (tk.type != TK_PARENTHESIS_OPEN) {
                                SetExpectedAfterError("(", "hint_enum");
                                return ShaderStatus::ParseError;
                            }

                            while (true) {
                                tk = GetToken();

                                if (tk.type != TK_STRING_CONSTANT) {
                                    SetError("Expected a string constant.");
                                    return ShaderStatus::ParseError;
                                }

                                uniform.hintEnumNames.push_back(tk.text);

                                tk = GetToken();

                                if (tk.type == TK_PARENTHESIS_CLOSE) {
                                    break;
                                } else if (tk.type != TK_COMMA) {
                                    SetError("Expected ',' or ')' after string constant.");
                                    return ShaderStatus::ParseError;
                                }
                            }

                            newHint = ShaderNode::Uniform::HINT_ENUM;
                        } break;
                        case TK_HINT_NO_STORAGE: {
                            unsetPropertyUsage = PROPERTY_USAGE_STORAGE;
                        } break;
                        case TK_HINT_NO_EDITOR: {
                            unsetPropertyUsage = PROPERTY_USAGE_EDITOR;
                        } break;
                        case TK_HINT_INSTANCE_INDEX: {
                            if (customInstanceIndex != -1) {
                                SetError(
                                    std::format("Can only specify '{}' once.", "instance_index"));
                                return ShaderStatus::ParseError;
                            }

                            tk = GetToken();
                            if (tk.type != TK_PARENTHESIS_OPEN) {
                                SetExpectedAfterError("(", "instance_index");
                                return ShaderStatus::ParseError;
                            }

                            tk = GetToken();

                            if (tk.type == TK_OP_SUB) {
                                SetError("The instance index can't be negative.");
                                return ShaderStatus::ParseError;
                            }

                            if (!tk.IsIntegerConstant()) {
                                SetError("Expected an integer constant.");
                                return ShaderStatus::ParseError;
                            }

                            customInstanceIndex = static_cast<int>(tk.constant);
                            m_CurrentUniformInstanceIndexDefined = true;

                            if (customInstanceIndex >= MAX_INSTANCE_UNIFORM_INDICES) {
                                SetError(std::format("Allowed instance uniform indices must be "
                                                     "within [0..{}] range.",
                                                     MAX_INSTANCE_UNIFORM_INDICES - 1));
                                return ShaderStatus::ParseError;
                            }

                            tk = GetToken();

                            if (tk.type != TK_PARENTHESIS_CLOSE) {
                                SetExpectedError(")");
                                return ShaderStatus::ParseError;
                            }
                        } break;
                        case TK_HINT_SCREEN_TEXTURE: {
                            newHint = ShaderNode::Uniform::HINT_SCREEN_TEXTURE;
                            --textureUniforms;
                            --textureBinding;
                            if (m_ShaderTypeIdentifier != std::string() &&
                                !(std::string(m_ShaderTypeIdentifier) == "spatial" ||
                                  std::string(m_ShaderTypeIdentifier) == "canvas_item")) {
                                SetError(std::format(
                                    "'hint_screen_texture' is not supported in '{}' shaders.",
                                    m_ShaderTypeIdentifier));
                                return ShaderStatus::ParseError;
                            }
                        } break;
                        case TK_HINT_NORMAL_ROUGHNESS_TEXTURE: {
                            newHint = ShaderNode::Uniform::HINT_NORMAL_ROUGHNESS_TEXTURE;
                            --textureUniforms;
                            --textureBinding;
                            if (kLowEndRenderer) {
                                SetError("'hint_normal_roughness_texture' is only available when "
                                         "using the Forward+ renderer.");
                                return ShaderStatus::ParseError;
                            }
                            if (m_ShaderTypeIdentifier != std::string() &&
                                std::string(m_ShaderTypeIdentifier) != "spatial") {
                                SetError(std::format("'hint_normal_roughness_texture' is not "
                                                     "supported in '{}' shaders.",
                                                     m_ShaderTypeIdentifier));
                                return ShaderStatus::ParseError;
                            }
                        } break;
                        case TK_HINT_DEPTH_TEXTURE: {
                            newHint = ShaderNode::Uniform::HINT_DEPTH_TEXTURE;
                            --textureUniforms;
                            --textureBinding;
                            if (m_ShaderTypeIdentifier != std::string() &&
                                std::string(m_ShaderTypeIdentifier) != "spatial") {
                                SetError(std::format(
                                    "'hint_depth_texture' is not supported in '{}' shaders.",
                                    m_ShaderTypeIdentifier));
                                return ShaderStatus::ParseError;
                            }
                        } break;
                        case TK_HINT_BLIT_SOURCE0: {
                            newHint = ShaderNode::Uniform::HINT_BLIT_SOURCE0;
                            --textureUniforms;
                            --textureBinding;
                            if (m_ShaderTypeIdentifier != std::string() &&
                                std::string(m_ShaderTypeIdentifier) != "texture_blit") {
                                SetError(std::format(
                                    "'hint_blit_source' is not supported in '{}' shaders.",
                                    m_ShaderTypeIdentifier));
                                return ShaderStatus::ParseError;
                            }
                        } break;
                        case TK_HINT_BLIT_SOURCE1: {
                            newHint = ShaderNode::Uniform::HINT_BLIT_SOURCE1;
                            --textureUniforms;
                            --textureBinding;
                            if (m_ShaderTypeIdentifier != std::string() &&
                                std::string(m_ShaderTypeIdentifier) != "texture_blit") {
                                SetError(std::format(
                                    "'hint_blit_source' is not supported in '{}' shaders.",
                                    m_ShaderTypeIdentifier));
                                return ShaderStatus::ParseError;
                            }
                        } break;
                        case TK_HINT_BLIT_SOURCE2: {
                            newHint = ShaderNode::Uniform::HINT_BLIT_SOURCE2;
                            --textureUniforms;
                            --textureBinding;
                            if (m_ShaderTypeIdentifier != std::string() &&
                                std::string(m_ShaderTypeIdentifier) != "texture_blit") {
                                SetError(std::format(
                                    "'hint_blit_source' is not supported in '{}' shaders.",
                                    m_ShaderTypeIdentifier));
                                return ShaderStatus::ParseError;
                            }
                        } break;
                        case TK_HINT_BLIT_SOURCE3: {
                            newHint = ShaderNode::Uniform::HINT_BLIT_SOURCE3;
                            --textureUniforms;
                            --textureBinding;
                            if (m_ShaderTypeIdentifier != std::string() &&
                                std::string(m_ShaderTypeIdentifier) != "texture_blit") {
                                SetError(std::format(
                                    "'hint_blit_source' is not supported in '{}' shaders.",
                                    m_ShaderTypeIdentifier));
                                return ShaderStatus::ParseError;
                            }
                        } break;
                        case TK_FILTER_NEAREST: {
                            newFilter = FILTER_NEAREST;
                        } break;
                        case TK_FILTER_LINEAR: {
                            newFilter = FILTER_LINEAR;
                        } break;
                        case TK_FILTER_NEAREST_MIPMAP: {
                            newFilter = FILTER_NEAREST_MIPMAP;
                        } break;
                        case TK_FILTER_LINEAR_MIPMAP: {
                            newFilter = FILTER_LINEAR_MIPMAP;
                        } break;
                        case TK_FILTER_NEAREST_MIPMAP_ANISOTROPIC: {
                            newFilter = FILTER_NEAREST_MIPMAP_ANISOTROPIC;
                        } break;
                        case TK_FILTER_LINEAR_MIPMAP_ANISOTROPIC: {
                            newFilter = FILTER_LINEAR_MIPMAP_ANISOTROPIC;
                        } break;
                        case TK_REPEAT_DISABLE: {
                            newRepeat = REPEAT_DISABLE;
                        } break;
                        case TK_REPEAT_ENABLE: {
                            newRepeat = REPEAT_ENABLE;
                        } break;

                        default:
                            break;
                        }

                        bool isSamplerHint =
                            newHint != ShaderNode::Uniform::HINT_NONE &&
                            newHint != ShaderNode::Uniform::HINT_SOURCE_COLOR &&
                            newHint != ShaderNode::Uniform::HINT_COLOR_CONVERSION_DISABLED &&
                            newHint != ShaderNode::Uniform::HINT_RANGE &&
                            newHint != ShaderNode::Uniform::HINT_ENUM;
                        if (((newFilter != FILTER_DEFAULT || newRepeat != REPEAT_DEFAULT) ||
                             isSamplerHint) &&
                            !IsSamplerType(type)) {
                            SetError("This hint is only for sampler types.");
                            return ShaderStatus::ParseError;
                        }

                        if (newHint != ShaderNode::Uniform::HINT_NONE) {
                            if (uniform.hint != ShaderNode::Uniform::HINT_NONE) {
                                if (uniform.hint == newHint) {
                                    SetError(std::format("Duplicated hint: '{}'.",
                                                         GetUniformHintName(newHint)));
                                } else {
                                    SetError(std::format("Redefinition of hint: '{}'. The hint "
                                                         "has already been set to '{}'.",
                                                         GetUniformHintName(newHint),
                                                         GetUniformHintName(uniform.hint)));
                                }
                                return ShaderStatus::ParseError;
                            } else {
                                uniform.hint = newHint;
                                m_CurrentUniformHint = newHint;
                            }
                        }

                        if (unsetPropertyUsage != PROPERTY_USAGE_NONE) {
                            if (!(uniform.propertyUsage & unsetPropertyUsage)) {
                                SetError(std::format("Duplicated property usage flag '{}'.",
                                                     GetUnsetPropertyUsageName(unsetPropertyUsage)));
                                return ShaderStatus::ParseError;
                            } else {
                                uniform.propertyUsage &= ~unsetPropertyUsage;
                                m_CurrentPropertyUsage = uniform.propertyUsage;
                            }
                        }

                        if (newFilter != FILTER_DEFAULT) {
                            if (uniform.filter != FILTER_DEFAULT) {
                                if (uniform.filter == newFilter) {
                                    SetError(std::format("Duplicated filter mode: '{}'.",
                                                         GetTextureFilterName(newFilter)));
                                } else {
                                    SetError(
                                        std::format("Redefinition of filter mode: '{}'. The "
                                                    "filter mode has already been set to '{}'.",
                                                    GetTextureFilterName(newFilter),
                                                    GetTextureFilterName(uniform.filter)));
                                }
                                return ShaderStatus::ParseError;
                            } else {
                                uniform.filter = newFilter;
                                m_CurrentUniformFilter = newFilter;
                            }
                        }

                        if (newRepeat != REPEAT_DEFAULT) {
                            if (uniform.repeat != REPEAT_DEFAULT) {
                                if (uniform.repeat == newRepeat) {
                                    SetError(std::format("Duplicated repeat mode: '{}'.",
                                                         GetTextureRepeatName(newRepeat)));
                                } else {
                                    SetError(
                                        std::format("Redefinition of repeat mode: '{}'. The "
                                                    "repeat mode has already been set to '{}'.",
                                                    GetTextureRepeatName(newRepeat),
                                                    GetTextureRepeatName(uniform.repeat)));
                                }
                                return ShaderStatus::ParseError;
                            } else {
                                uniform.repeat = newRepeat;
                                m_CurrentUniformRepeat = newRepeat;
                            }
                        }

                        tk = GetToken();

                    } while (tk.type == TK_COMMA);
                }

                if (uniformScope == ShaderNode::Uniform::SCOPE_INSTANCE) {
                    if (customInstanceIndex >= 0) {
                        uniform.instanceIndex = customInstanceIndex;
                    } else {
                        uniform.instanceIndex = instanceIndex++;
                        if (instanceIndex > MAX_INSTANCE_UNIFORM_INDICES) {
                            SetError(std::format(
                                "Too many '{}' uniforms in shader, maximum supported is {}.",
                                "instance", static_cast<int>(MAX_INSTANCE_UNIFORM_INDICES)));
                            return ShaderStatus::ParseError;
                        }
                    }
                }

                // reset scope for next uniform

                if (tk.type == TK_OP_ASSIGN) {
                    if (uniform.arraySize > 0) {
                        SetError("Setting default values to uniform arrays is not supported.");
                        return ShaderStatus::ParseError;
                    }

                    Node *expr = ParseAndReduceExpression(nullptr, constants);
                    if (!expr) {
                        return ShaderStatus::ParseError;
                    }
                    if (expr->type != Node::NODE_TYPE_CONSTANT) {
                        SetError("Expected constant expression after '='.");
                        return ShaderStatus::ParseError;
                    }

                    ConstantNode *cn = static_cast<ConstantNode *>(expr);

                    uniform.defaultValue.resize(std::ssize(cn->values));

                    if (!ConvertConstant(cn, uniform.type, uniform.defaultValue.data())) {
                        SetError(std::format("Can't convert constant to '{}'.",
                                             GetDatatypeName(uniform.type)));
                        return ShaderStatus::ParseError;
                    }
                    tk = GetToken();
                }

                m_Shader->uniforms[name] = uniform;
                if (m_CheckWarnings && HAS_WARNING(ShaderWarning::UNUSED_UNIFORM_FLAG)) {
                    m_UsedUniforms.insert_or_assign(name, Usage(m_TkLine));
                }

                // reset scope for next uniform
                uniformScope = ShaderNode::Uniform::SCOPE_LOCAL;

                if (tk.type != TK_SEMICOLON) {
                    SetExpectedError(";");
                    return ShaderStatus::ParseError;
                }

                m_KeywordCompletionContext = CF_GLOBAL_SPACE;
                m_CompletionType = COMPLETION_NONE;

                m_CurrentUniformHint = ShaderNode::Uniform::HINT_NONE;
                m_CurrentUniformFilter = FILTER_DEFAULT;
                m_CurrentUniformRepeat = REPEAT_DEFAULT;
                m_CurrentUniformInstanceIndexDefined = false;
                m_CurrentPropertyUsage = PROPERTY_USAGE_DEFAULT;
            } else { // varying
                ShaderNode::Varying varying;
                varying.type = type;
                varying.precision = precision;
                varying.interpolation = interpolation;
                varying.tkpos = prevPos;
                varying.arraySize = arraySize;

                tk = GetToken();
                if (tk.type != TK_SEMICOLON && tk.type != TK_BRACKET_OPEN) {
                    if (arraySize == 0) {
                        SetExpectedError(";", "[");
                    } else {
                        SetExpectedError(";");
                    }
                    return ShaderStatus::ParseError;
                }

                if (tk.type == TK_BRACKET_OPEN) {
                    ShaderStatus error = ParseArraySize(nullptr, constants, true, nullptr,
                                                        &varying.arraySize, nullptr);
                    if (error != ShaderStatus::Ok) {
                        return error;
                    }
                    tk = GetToken();
                }

                m_Shader->varyings[name] = varying;
                if (m_CheckWarnings && HAS_WARNING(ShaderWarning::UNUSED_VARYING_FLAG)) {
                    m_UsedVaryings.insert_or_assign(name, Usage(m_TkLine));
                }
            }

        } break;
        case TK_UNIFORM_GROUP: {
            tk = GetToken();
            if (tk.type == TK_IDENTIFIER) {
                m_CurrentUniformGroupName = tk.text;

                tk = GetToken();
                while (tk.type == TK_PERIOD) {
                    tk = GetToken();

                    if (tk.type == TK_IDENTIFIER) {
                        m_CurrentUniformGroupName += "/" + tk.text;
                    } else {
                        SetError("Expected an uniform subgroup identifier.");
                        return ShaderStatus::ParseError;
                    }

                    tk = GetToken();
                }

                if (tk.type != TK_SEMICOLON) {
                    SetExpectedError(";", ".");
                    return ShaderStatus::ParseError;
                }
            } else {
                if (tk.type != TK_SEMICOLON) {
                    if (m_CurrentUniformGroupName.empty()) {
                        SetError("Expected an uniform group identifier.");
                    } else {
                        SetError("Expected an uniform group identifier or `;`.");
                    }
                    return ShaderStatus::ParseError;
                } else if (m_CurrentUniformGroupName.empty()) {
                    SetError("Group needs to be opened before.");
                    return ShaderStatus::ParseError;
                } else {
                    m_CurrentUniformGroupName = "";
                }
            }
        } break;
        case TK_SHADER_TYPE: {
            SetError("Shader type is already defined.");
            return ShaderStatus::ParseError;
        } break;
        default: {
            // function or constant variable

            bool isConstant = false;
            bool isStruct = false;
            std::string structName;
            DataPrecision precision = PRECISION_DEFAULT;
            DataType type;
            std::string name;
            int arraySize = 0;

            if (tk.type == TK_CONST) {
                isConstant = true;
                tk = GetToken();
            }

            if (IsTokenPrecision(tk.type)) {
                precision = GetTokenPrecision(tk.type);
                tk = GetToken();
            }

            if (m_Shader->structs.contains(tk.text)) {
                isStruct = true;
                structName = tk.text;
            } else {
                if (LookupNext(next)) {
                    if (next.type == TK_UNIFORM) {
                        m_KeywordCompletionContext = CF_UNIFORM_QUALIFIER;
                    }
                }
                if (!IsTokenDatatype(tk.type)) {
                    SetError("Expected constant, function, uniform or varying.");
                    return ShaderStatus::ParseError;
                }

                if (!IsTokenVariableDatatype(tk.type)) {
                    if (isConstant) {
                        SetError("Invalid constant type (samplers are not allowed).");
                    } else {
                        SetError("Invalid function type (samplers are not allowed).");
                    }
                    return ShaderStatus::ParseError;
                }
            }

            if (isStruct) {
                type = TYPE_STRUCT;
            } else {
                type = GetTokenDatatype(tk.type);
            }

            if (precision != PRECISION_DEFAULT &&
                ValidatePrecision(type, precision) != ShaderStatus::Ok) {
                return ShaderStatus::ParseError;
            }

            prevPos = GetTkpos();
            tk = GetToken();

            m_KeywordCompletionContext = CF_UNSPECIFIED;

            bool unknownSize = false;
            bool fixedArraySize = false;

            if (tk.type == TK_BRACKET_OPEN) {
                ShaderStatus error = ParseArraySize(nullptr, constants, !isConstant, nullptr,
                                                    &arraySize, &unknownSize);
                if (error != ShaderStatus::Ok) {
                    return error;
                }
                fixedArraySize = true;
                prevPos = GetTkpos();
            }

            SetTkpos(prevPos);

            GetCompletableIdentifier(nullptr, COMPLETION_MAIN_FUNCTION, name);

            if (name == std::string()) {
                if (isConstant) {
                    SetError("Expected an identifier or '[' after type.");
                } else {
                    SetError("Expected a function name after type.");
                }
                return ShaderStatus::ParseError;
            }

            IdentifierType itype;
            if (m_Shader->structs.contains(name) ||
                (FindIdentifier(nullptr, false, constants, name, nullptr, &itype) &&
                 itype != IDENTIFIER_FUNCTION) ||
                HasBuiltin(functions, name, !isConstant)) {
                SetRedefinitionError(std::string(name));
                return ShaderStatus::ParseError;
            }

            tk = GetToken();
            if (tk.type != TK_PARENTHESIS_OPEN) {
                if (type == TYPE_VOID) {
                    SetError("Expected '(' after function identifier.");
                    return ShaderStatus::ParseError;
                }

                // variable
                while (true) {
                    ShaderNode::Constant constant;
                    constant.name = name;
                    constant.type = isStruct ? TYPE_STRUCT : type;
                    constant.structName = structName;
                    constant.precision = precision;
                    constant.initializer = nullptr;
                    constant.arraySize = arraySize;
                    m_IsConstDecl = true;

                    if (tk.type == TK_BRACKET_OPEN) {
                        ShaderStatus error = ParseArraySize(nullptr, constants, false, nullptr,
                                                            &constant.arraySize, &unknownSize);
                        if (error != ShaderStatus::Ok) {
                            return error;
                        }
                        tk = GetToken();
                    }

                    if (tk.type == TK_OP_ASSIGN) {
                        if (!isConstant) {
                            SetError(
                                std::format("Global non-constant variables are not supported. "
                                            "Expected '{}' keyword before constant definition.",
                                            "const"));
                            return ShaderStatus::ParseError;
                        }

                        if (constant.arraySize > 0 || unknownSize) {
                            bool fullDef = false;

                            VariableDeclarationNode::Declaration decl;
                            decl.name = name;
                            decl.size = constant.arraySize;

                            tk = GetToken();

                            if (tk.type != TK_CURLY_BRACKET_OPEN) {
                                if (unknownSize) {
                                    SetExpectedError("{");
                                    return ShaderStatus::ParseError;
                                }

                                fullDef = true;

                                DataPrecision precision2 = PRECISION_DEFAULT;
                                if (IsTokenPrecision(tk.type)) {
                                    precision2 = GetTokenPrecision(tk.type);
                                    tk = GetToken();
                                    if (!IsTokenNonvoidDatatype(tk.type)) {
                                        SetError("Expected data type after precision modifier.");
                                        return ShaderStatus::ParseError;
                                    }
                                }

                                std::string structName2;
                                DataType type2;

                                if (m_Shader->structs.contains(tk.text)) {
                                    type2 = TYPE_STRUCT;
                                    structName2 = tk.text;
                                } else {
                                    if (!IsTokenVariableDatatype(tk.type)) {
                                        SetError("Invalid data type for the array.");
                                        return ShaderStatus::ParseError;
                                    }
                                    type2 = GetTokenDatatype(tk.type);
                                }

                                int arraySize2 = 0;
                                tk = GetToken();

                                if (tk.type == TK_BRACKET_OPEN) {
                                    bool isUnknownSize = false;
                                    ShaderStatus error =
                                        ParseArraySize(nullptr, constants, false, nullptr,
                                                       &arraySize2, &isUnknownSize);
                                    if (error != ShaderStatus::Ok) {
                                        return error;
                                    }
                                    if (isUnknownSize) {
                                        arraySize2 = constant.arraySize;
                                    }
                                    tk = GetToken();
                                } else {
                                    SetExpectedError("[");
                                    return ShaderStatus::ParseError;
                                }

                                if (constant.precision != precision2 || constant.type != type2 ||
                                    structName != structName2 || constant.arraySize != arraySize2) {
                                    std::string from;
                                    if (type2 == TYPE_STRUCT) {
                                        from += structName2;
                                    } else {
                                        if (precision2 != PRECISION_DEFAULT) {
                                            from += GetPrecisionName(precision2);
                                            from += " ";
                                        }
                                        from += GetDatatypeName(type2);
                                    }
                                    from += "[";
                                    from += std::to_string(arraySize2);
                                    from += "]'";

                                    std::string to;
                                    if (type == TYPE_STRUCT) {
                                        to += structName;
                                    } else {
                                        if (precision != PRECISION_DEFAULT) {
                                            to += GetPrecisionName(precision);
                                            to += " ";
                                        }
                                        to += GetDatatypeName(type);
                                    }
                                    to += "[";
                                    to += std::to_string(constant.arraySize);
                                    to += "]'";

                                    SetError(
                                        std::format("Cannot convert from '{}' to '{}'.", from, to));
                                    return ShaderStatus::ParseError;
                                }
                            }

                            bool curly = tk.type == TK_CURLY_BRACKET_OPEN;

                            if (unknownSize) {
                                if (!curly) {
                                    SetExpectedError("{");
                                    return ShaderStatus::ParseError;
                                }
                            } else {
                                if (fullDef) {
                                    if (curly) {
                                        SetExpectedError("(");
                                        return ShaderStatus::ParseError;
                                    }
                                }
                            }

                            if (tk.type == TK_PARENTHESIS_OPEN || curly) { // initialization
                                while (true) {
                                    Node *n = ParseAndReduceExpression(nullptr, constants);
                                    if (!n) {
                                        return ShaderStatus::ParseError;
                                    }

                                    if (n->type == Node::NODE_TYPE_OPERATOR &&
                                        static_cast<OperatorNode *>(n)->op == OP_CALL) {
                                        SetError("Expected constant expression.");
                                        return ShaderStatus::ParseError;
                                    }

                                    if (!CompareDatatypes(constant.type, structName, 0,
                                                          n->GetDatatype(), n->GetDatatypeName(),
                                                          0)) {
                                        return ShaderStatus::ParseError;
                                    }

                                    tk = GetToken();
                                    if (tk.type == TK_COMMA) {
                                        decl.initializer.push_back(n);
                                        continue;
                                    } else if (!curly && tk.type == TK_PARENTHESIS_CLOSE) {
                                        decl.initializer.push_back(n);
                                        break;
                                    } else if (curly && tk.type == TK_CURLY_BRACKET_CLOSE) {
                                        decl.initializer.push_back(n);
                                        break;
                                    } else {
                                        if (curly) {
                                            SetExpectedError("}", ",");
                                        } else {
                                            SetExpectedError(")", ",");
                                        }
                                        return ShaderStatus::ParseError;
                                    }
                                }
                                if (unknownSize) {
                                    decl.size = decl.initializer.size();
                                    constant.arraySize = decl.initializer.size();
                                } else if (std::ssize(decl.initializer) != constant.arraySize) {
                                    SetError(std::format(
                                        "Array size mismatch. Expected {} elements (found {}).",
                                        constant.arraySize, decl.initializer.size()));
                                    return ShaderStatus::ParseError;
                                }
                            } else {
                                SetExpectedError("(");
                                return ShaderStatus::ParseError;
                            }

                            arraySize = constant.arraySize;

                            ConstantNode *expr = AllocNode<ConstantNode>();

                            expr->datatype = constant.type;

                            expr->structName = constant.structName;

                            expr->arraySize = constant.arraySize;

                            expr->arrayDeclarations.push_back(decl);

                            constant.initializer = static_cast<ConstantNode *>(expr);
                        } else {
                            if (constant.type == DataType::TYPE_BOOL) {
                                m_KeywordCompletionContext = CF_BOOLEAN;
                            }

                            // variable created with assignment! must parse an expression
                            Node *expr = ParseAndReduceExpression(nullptr, constants);
                            if (!expr) {
                                return ShaderStatus::ParseError;
                            }
                            if (constant.type == DataType::TYPE_BOOL) {
                                m_KeywordCompletionContext = CF_GLOBAL_SPACE;
                            }
                            if (expr->type == Node::NODE_TYPE_OPERATOR &&
                                static_cast<OperatorNode *>(expr)->op == OP_CALL) {
                                OperatorNode *op = static_cast<OperatorNode *>(expr);
                                for (int i = 1; i < std::ssize(op->arguments); i++) {
                                    if (!CheckNodeConstness(op->arguments[i])) {
                                        SetError(
                                            std::format("Expected constant expression for "
                                                        "argument {} of function call after '='.",
                                                        i - 1));
                                        return ShaderStatus::ParseError;
                                    }
                                }
                            }

                            constant.initializer = expr;

                            if (!CompareDatatypes(type, structName, 0, expr->GetDatatype(),
                                                  expr->GetDatatypeName(), expr->GetArraySize())) {
                                return ShaderStatus::ParseError;
                            }
                        }
                        tk = GetToken();
                    } else {
                        if (constant.arraySize > 0 || unknownSize) {
                            SetError("Expected array initialization.");
                            return ShaderStatus::ParseError;
                        } else {
                            SetError("Expected initialization of constant.");
                            return ShaderStatus::ParseError;
                        }
                    }

                    m_Shader->constants[name] = constant;
                    m_Shader->vconstants.push_back(constant);
                    if (m_CheckWarnings && HAS_WARNING(ShaderWarning::UNUSED_CONSTANT_FLAG)) {
                        m_UsedConstants.insert_or_assign(name, Usage(m_TkLine));
                    }

                    if (tk.type == TK_COMMA) {
                        tk = GetToken();
                        if (tk.type != TK_IDENTIFIER) {
                            SetError("Expected an identifier after type.");
                            return ShaderStatus::ParseError;
                        }

                        name = tk.text;
                        if (FindIdentifier(nullptr, false, constants, name)) {
                            SetRedefinitionError(std::string(name));
                            return ShaderStatus::ParseError;
                        }

                        if (HasBuiltin(functions, name)) {
                            SetRedefinitionError(std::string(name));
                            return ShaderStatus::ParseError;
                        }

                        tk = GetToken();

                        if (!fixedArraySize) {
                            arraySize = 0;
                        }
                        unknownSize = false;

                    } else if (tk.type == TK_SEMICOLON) {
                        m_IsConstDecl = false;
                        break;
                    } else {
                        SetExpectedError(",", ";");
                        return ShaderStatus::ParseError;
                    }
                }

                break;
            }

            if (isConstant) {
                SetError(std::format("'{}' qualifier cannot be used with a function return type.",
                                     "const"));
                return ShaderStatus::ParseError;
            }

            FunctionInfo builtins;
            if (functions.contains(name)) {
                builtins = functions.at(name);
            }

            if (functions.contains(kGlobalFunction)) { // Adds global variables: 'TIME'
                for (const auto &E : functions.at(kGlobalFunction).builtIns) {
                    builtins.builtIns.insert_or_assign(E.first, E.second);
                }
            }

            if (functions.contains(kConstantsFunction)) { // Adds global constants: 'PI', 'TAU', 'E'
                for (const auto &E : functions.at(kConstantsFunction).builtIns) {
                    builtins.builtIns.insert_or_assign(E.first, E.second);
                }
            }

            for (int i = 0; i < std::ssize(m_Shader->vfunctions); i++) {
                if (!m_Shader->vfunctions[i].callable && m_Shader->vfunctions[i].name == name) {
                    SetRedefinitionError(std::string(name));
                    return ShaderStatus::ParseError;
                }
            }

            ShaderNode::Function function;

            function.callable = !functions.contains(name);
            function.name = name;
            function.rname = name;

            FunctionNode *funcNode = AllocNode<FunctionNode>();
            function.function = funcNode;

            funcNode->name = name;
            funcNode->rname = name;
            funcNode->returnType = type;
            funcNode->returnStructName = structName;
            funcNode->returnPrecision = precision;
            funcNode->returnArraySize = arraySize;

            if (functions.contains(name)) {
                funcNode->canDiscard = functions.at(name).canDiscard;
            } else {
                funcNode->canDiscard = m_IsDiscardSupported; // Allow use it for custom functions
                                                             // (in supported shader types).
            }

            if (!m_FunctionOverloadCount.contains(name)) {
                m_FunctionOverloadCount.insert_or_assign(name, 0);
            } else {
                m_FunctionOverloadCount[name]++;
            }

            funcNode->body = AllocNode<BlockNode>();
            funcNode->body->parentFunction = funcNode;

            tk = GetToken();

            while (true) {
                if (tk.type == TK_PARENTHESIS_CLOSE) {
                    break;
                }
                m_KeywordCompletionContext = CF_CONST_KEYWORD | CF_FUNC_DECL_PARAM_SPEC |
                                             CF_PRECISION_MODIFIER |
                                             CF_FUNC_DECL_PARAM_TYPE; // eg. const in mediump float

                if (LookupNext(next)) {
                    if (next.type == TK_CONST) {
                        m_KeywordCompletionContext = CF_UNSPECIFIED;
                    } else if (IsTokenArgQual(next.type)) {
                        m_KeywordCompletionContext = CF_CONST_KEYWORD;
                    } else if (IsTokenPrecision(next.type)) {
                        m_KeywordCompletionContext =
                            (CF_CONST_KEYWORD | CF_FUNC_DECL_PARAM_SPEC | CF_FUNC_DECL_PARAM_TYPE);
                    } else if (IsTokenDatatype(next.type)) {
                        m_KeywordCompletionContext =
                            (CF_CONST_KEYWORD | CF_FUNC_DECL_PARAM_SPEC | CF_PRECISION_MODIFIER);
                    }
                }

                bool paramIsConst = false;
                if (tk.type == TK_CONST) {
                    paramIsConst = true;
                    tk = GetToken();
                    if (m_KeywordCompletionContext & CF_CONST_KEYWORD) {
                        m_KeywordCompletionContext ^= CF_CONST_KEYWORD;
                    }

                    if (LookupNext(next)) {
                        if (IsTokenArgQual(next.type)) {
                            m_KeywordCompletionContext = CF_UNSPECIFIED;
                        } else if (IsTokenPrecision(next.type)) {
                            m_KeywordCompletionContext =
                                (CF_FUNC_DECL_PARAM_SPEC | CF_FUNC_DECL_PARAM_TYPE);
                        } else if (IsTokenDatatype(next.type)) {
                            m_KeywordCompletionContext =
                                (CF_FUNC_DECL_PARAM_SPEC | CF_PRECISION_MODIFIER);
                        }
                    }
                }

                ArgumentQualifier paramQualifier = ARGUMENT_QUALIFIER_IN;
                if (IsTokenArgQual(tk.type)) {
                    bool error = false;
                    switch (tk.type) {
                    case TK_ARG_IN: {
                        paramQualifier = ARGUMENT_QUALIFIER_IN;
                    } break;
                    case TK_ARG_OUT: {
                        if (paramIsConst) {
                            SetError(std::format("The '{}' qualifier cannot be used within a "
                                                 "function parameter declared with '{}'.",
                                                 "out", "const"));
                            error = true;
                        }
                        paramQualifier = ARGUMENT_QUALIFIER_OUT;
                    } break;
                    case TK_ARG_INOUT: {
                        if (paramIsConst) {
                            SetError(std::format("The '{}' qualifier cannot be used within a "
                                                 "function parameter declared with '{}'.",
                                                 "inout", "const"));
                            error = true;
                        }
                        paramQualifier = ARGUMENT_QUALIFIER_INOUT;
                    } break;
                    default:
                        error = true;
                        break;
                    }
                    tk = GetToken();
                    if (m_KeywordCompletionContext & CF_CONST_KEYWORD) {
                        m_KeywordCompletionContext ^= CF_CONST_KEYWORD;
                    }
                    if (m_KeywordCompletionContext & CF_FUNC_DECL_PARAM_SPEC) {
                        m_KeywordCompletionContext ^= CF_FUNC_DECL_PARAM_SPEC;
                    }

                    if (LookupNext(next)) {
                        if (IsTokenPrecision(next.type)) {
                            m_KeywordCompletionContext = CF_FUNC_DECL_PARAM_TYPE;
                        } else if (IsTokenDatatype(next.type)) {
                            m_KeywordCompletionContext = CF_PRECISION_MODIFIER;
                        }
                    }
                    if (error) {
                        return ShaderStatus::ParseError;
                    }
                }

                DataType paramType;
                std::string paramName;
                std::string paramStructName;
                DataPrecision paramPrecision = PRECISION_DEFAULT;
                int argArraySize = 0;

                if (IsTokenPrecision(tk.type)) {
                    paramPrecision = GetTokenPrecision(tk.type);
                    tk = GetToken();
                    if (m_KeywordCompletionContext & CF_CONST_KEYWORD) {
                        m_KeywordCompletionContext ^= CF_CONST_KEYWORD;
                    }
                    if (m_KeywordCompletionContext & CF_FUNC_DECL_PARAM_SPEC) {
                        m_KeywordCompletionContext ^= CF_FUNC_DECL_PARAM_SPEC;
                    }
                    if (m_KeywordCompletionContext & CF_PRECISION_MODIFIER) {
                        m_KeywordCompletionContext ^= CF_PRECISION_MODIFIER;
                    }

                    if (LookupNext(next)) {
                        if (IsTokenDatatype(next.type)) {
                            m_KeywordCompletionContext = CF_UNSPECIFIED;
                        }
                    }
                }

                isStruct = false;

                if (m_Shader->structs.contains(tk.text)) {
                    isStruct = true;
                    paramStructName = tk.text;
                    if (m_CheckWarnings && HAS_WARNING(ShaderWarning::UNUSED_STRUCT_FLAG) &&
                        m_UsedStructs.contains(paramStructName)) {
                        m_UsedStructs[paramStructName].used = true;
                    }
                }

                if (!isStruct && !IsTokenDatatype(tk.type)) {
                    SetError("Expected a valid data type for argument.");
                    return ShaderStatus::ParseError;
                }

                if (paramQualifier == ARGUMENT_QUALIFIER_OUT ||
                    paramQualifier == ARGUMENT_QUALIFIER_INOUT) {
                    if (IsSamplerType(GetTokenDatatype(tk.type))) {
                        SetError("Opaque types cannot be output parameters.");
                        return ShaderStatus::ParseError;
                    }
                }

                if (isStruct) {
                    paramType = TYPE_STRUCT;
                } else {
                    paramType = GetTokenDatatype(tk.type);
                    if (paramType == TYPE_VOID) {
                        SetError("Void type not allowed as argument.");
                        return ShaderStatus::ParseError;
                    }
                }

                if (paramPrecision != PRECISION_DEFAULT &&
                    ValidatePrecision(paramType, paramPrecision) != ShaderStatus::Ok) {
                    return ShaderStatus::ParseError;
                }
                m_KeywordCompletionContext = CF_UNSPECIFIED;
                tk = GetToken();

                if (tk.type == TK_BRACKET_OPEN) {
                    ShaderStatus error =
                        ParseArraySize(nullptr, constants, true, nullptr, &argArraySize, nullptr);
                    if (error != ShaderStatus::Ok) {
                        return error;
                    }
                    tk = GetToken();
                }
                if (tk.type != TK_IDENTIFIER) {
                    SetError("Expected an identifier for argument name.");
                    return ShaderStatus::ParseError;
                }

                paramName = tk.text;

                if (FindIdentifier(funcNode->body, false, builtins, paramName,
                                   (ShaderLanguage::DataType *)nullptr, &itype)) {
                    if (itype != IDENTIFIER_FUNCTION) {
                        SetRedefinitionError(std::string(paramName));
                        return ShaderStatus::ParseError;
                    }
                }

                if (HasBuiltin(functions, paramName)) {
                    SetRedefinitionError(std::string(paramName));
                    return ShaderStatus::ParseError;
                }

                FunctionNode::Argument arg;
                arg.type = paramType;
                arg.name = paramName;
                arg.structName = paramStructName;
                arg.precision = paramPrecision;
                arg.qualifier = paramQualifier;
                arg.texArgumentCheck = false;
                arg.texBuiltinCheck = false;
                arg.texArgumentFilter = FILTER_DEFAULT;
                arg.texArgumentRepeat = REPEAT_DEFAULT;
                arg.isConst = paramIsConst;

                tk = GetToken();
                if (tk.type == TK_BRACKET_OPEN) {
                    ShaderStatus error =
                        ParseArraySize(nullptr, constants, true, nullptr, &argArraySize, nullptr);
                    if (error != ShaderStatus::Ok) {
                        return error;
                    }
                    tk = GetToken();
                }

                arg.arraySize = argArraySize;
                funcNode->arguments.push_back(arg);

                if (tk.type == TK_COMMA) {
                    tk = GetToken();
                    // do none and go on
                } else if (tk.type != TK_PARENTHESIS_CLOSE) {
                    SetExpectedError(",", ")");
                    return ShaderStatus::ParseError;
                }
            }

            // Searches for function index and check for the exact duplicate in overloads.
            int functionIndex = 0;
            for (int i = 0; i < std::ssize(m_Shader->vfunctions); i++) {
                if (!m_Shader->vfunctions[i].callable || m_Shader->vfunctions[i].rname != name) {
                    continue;
                }

                functionIndex++;

                if (std::ssize(m_Shader->vfunctions[i].function->arguments) !=
                    std::ssize(funcNode->arguments)) {
                    continue;
                }

                bool isSame = true;

                for (int j = 0; j < std::ssize(m_Shader->vfunctions[i].function->arguments); j++) {
                    FunctionNode::Argument a = funcNode->arguments[j];
                    FunctionNode::Argument b = m_Shader->vfunctions[i].function->arguments[j];

                    if (a.type == b.type && a.arraySize == b.arraySize) {
                        if (a.type == TYPE_STRUCT) {
                            isSame = a.structName == b.structName;
                        }
                    } else {
                        isSame = false;
                    }

                    if (!isSame) {
                        break;
                    }
                }

                if (isSame) {
                    SetRedefinitionError(std::string(name));
                    return ShaderStatus::ParseError;
                }
            }

            // Creates a fake name for function overload, which will be replaced by the real name by
            // the compiler.
            std::string name2 = name;
            if (functionIndex > 0) {
                name2 = std::format("{}@{}", name, std::to_string(functionIndex + 1));

                function.name = name2;
                funcNode->name = name2;
            }

            m_Shader->functions.insert_or_assign(name2, function);
            m_Shader->vfunctions.push_back(function);

            CallInfo callInfo;
            callInfo.name = name2;
            m_CallsInfo.insert_or_assign(name2, callInfo);

            if (m_CheckWarnings && HAS_WARNING(ShaderWarning::UNUSED_FUNCTION_FLAG) &&
                !functions.contains(name)) {
                m_UsedFunctions.insert_or_assign(name2, Usage(m_TkLine));
            }

            if (functions.contains(name)) {
                // if one of the core functions, make sure they are of the correct form
                if (std::ssize(funcNode->arguments) > 0) {
                    SetError(std::format("Function '{}' expects no arguments.", std::string(name)));
                    return ShaderStatus::ParseError;
                }
                if (funcNode->returnType != TYPE_VOID) {
                    SetError(std::format("Function '{}' must be of '{}' return type.",
                                         std::string(name), "void"));
                    return ShaderStatus::ParseError;
                }
            }

            // all good let's parse inside the function!
            tk = GetToken();
            if (tk.type != TK_CURLY_BRACKET_OPEN) {
                SetError("Expected a '{' to begin function.");
                return ShaderStatus::ParseError;
            }

            m_CurrentFunction = name2;

            m_KeywordCompletionContext = CF_BLOCK;
            ShaderStatus err = ParseBlock(funcNode->body, builtins);
            if (err != ShaderStatus::Ok) {
                return err;
            }
            m_KeywordCompletionContext = CF_GLOBAL_SPACE;
            if (funcNode->returnType != DataType::TYPE_VOID) {
                BlockNode *block = funcNode->body;
                if (FindLastFlowOpInBlock(block, FlowOperation::FLOW_OP_RETURN) !=
                    ShaderStatus::Ok) {
                    SetError(std::format(
                        "Expected at least one '{}' statement in a non-void function.", "return"));
                    return ShaderStatus::ParseError;
                }
            }
            m_CurrentFunction = std::string();
        }
        }

        tk = GetToken();
    }
    std::uint32_t varyingIndex = m_BaseVaryingIndex;
    // Godot asks its rendering utilities; Runic targets the 32 four-component varyings Vulkan
    // guarantees (maxVertexOutputComponents is at least 64; Godot keeps one slot for itself).
    std::uint32_t maxVaryings = kMaxShaderVaryings;

    for (const auto &kv : m_Shader->varyings) {
        if (kv.second.stage != ShaderNode::Varying::STAGE_FRAGMENT &&
            (kv.second.type > TYPE_BVEC4 && kv.second.type < TYPE_FLOAT) &&
            kv.second.interpolation != INTERPOLATION_FLAT) {
            SetTkpos(kv.second.tkpos);
            SetError(std::format("Varying with integer data type must be declared with `{}` "
                                 "interpolation qualifier.",
                                 "flat"));
            return ShaderStatus::ParseError;
        }

        if (varyingIndex + kv.second.GetSize() > maxVaryings) {
            SetTkpos(kv.second.tkpos);
            SetError(
                std::format("Too many varyings used in shader ({} used, maximum supported is {}).",
                            varyingIndex + kv.second.GetSize(), maxVaryings));
            return ShaderStatus::ParseError;
        }

        varyingIndex += kv.second.GetSize();
    }

    if (checkDeviceLimitWarnings && uniformBufferExceededLine != -1) {
        AddWarning(ShaderWarning::DEVICE_LIMIT_EXCEEDED, uniformBufferExceededLine,
                   "uniform buffer",
                   {std::to_string(uniformBufferSize), std::to_string(maxUniformBufferSize)});
    }
    return ShaderStatus::Ok;
}

bool ShaderLanguage::HasBuiltin(
    const std::unordered_map<std::string, ShaderLanguage::FunctionInfo> &functions,
    const std::string &name, bool checkGlobalFuncs) {
    if (checkGlobalFuncs && GlobalFuncSet().contains(name)) {
        return true;
    }

    for (const auto &E : functions) {
        if (E.second.builtIns.contains(name)) {
            return true;
        }
    }

    return false;
}

ShaderStatus ShaderLanguage::FindLastFlowOpInOp(ControlFlowNode *flow, FlowOperation op) {
    bool found = false;

    for (int i = std::ssize(flow->blocks) - 1; i >= 0; i--) {
        if (flow->blocks[i]->type == Node::NODE_TYPE_BLOCK) {
            BlockNode *lastBlock = static_cast<BlockNode *>(flow->blocks[i]);
            if (FindLastFlowOpInBlock(lastBlock, op) == ShaderStatus::Ok) {
                found = true;
                break;
            }
        }
    }
    if (found) {
        return ShaderStatus::Ok;
    }
    return ShaderStatus::Failed;
}

ShaderStatus ShaderLanguage::FindLastFlowOpInBlock(BlockNode *inBlock, FlowOperation op) {
    bool found = false;

    for (auto E = inBlock->statements.rbegin(); E != inBlock->statements.rend(); ++E) {
        if ((*E)->type == Node::NODE_TYPE_CONTROL_FLOW) {
            ControlFlowNode *flow = static_cast<ControlFlowNode *>((*E));
            if (flow->flowOp == op) {
                found = true;
                break;
            } else {
                if (FindLastFlowOpInOp(flow, op) == ShaderStatus::Ok) {
                    found = true;
                    break;
                }
            }
        } else if ((*E)->type == Node::NODE_TYPE_BLOCK) {
            BlockNode *block = static_cast<BlockNode *>((*E));
            if (FindLastFlowOpInBlock(block, op) == ShaderStatus::Ok) {
                found = true;
                break;
            }
        }
    }

    if (found) {
        return ShaderStatus::Ok;
    }
    return ShaderStatus::Failed;
}

ShaderStatus
ShaderLanguage::ParseShaderMode(bool isStencil, const std::vector<ModeInfo> &inModes,
                                std::unordered_map<std::string, std::string> &outDefinedModes) {
    std::string mode;
    GetCompletableIdentifier(nullptr, isStencil ? COMPLETION_STENCIL_MODE : COMPLETION_RENDER_MODE,
                             mode);

    if (mode == std::string()) {
        if (isStencil) {
            SetError("Expected an identifier for stencil mode.");
        } else {
            SetError("Expected an identifier for render mode.");
        }
        return ShaderStatus::ParseError;
    }

    const std::string smode = std::string(mode);

    std::vector<std::string> &currentModes =
        isStencil ? m_Shader->stencilModes : m_Shader->renderModes;

    if ((std::ranges::find(currentModes, mode) != currentModes.end())) {
        if (isStencil) {
            SetError(std::format("Duplicated stencil mode: '{}'.", smode));
        } else {
            SetError(std::format("Duplicated render mode: '{}'.", smode));
        }
        return ShaderStatus::ParseError;
    }

    bool found = false;

    if (m_IsShaderInc) {
        for (int i = 0; i < SHADER_MAX; i++) {
            const std::vector<ModeInfo> modes =
                isStencil ? ShaderTypes::Get().GetStencilModes(ShaderMode(i))
                          : ShaderTypes::Get().GetModes(ShaderMode(i));

            for (const ModeInfo &info : modes) {
                const std::string name = std::string(info.name);

                if (smode.starts_with(name)) {
                    if (!info.options.empty()) {
                        if (std::ranges::find(info.options, smode.substr(name.length() + 1)) != info.options.end()) {
                            found = true;

                            if (outDefinedModes.contains(name)) {
                                if (isStencil) {
                                    SetError(
                                        std::format("Redefinition of stencil mode: '{}'. The '{}' "
                                                    "mode has already been set to '{}'.",
                                                    smode, name, outDefinedModes[name]));
                                } else {
                                    SetError(
                                        std::format("Redefinition of render mode: '{}'. The '{}' "
                                                    "mode has already been set to '{}'.",
                                                    smode, name, outDefinedModes[name]));
                                }
                                return ShaderStatus::ParseError;
                            }
                            outDefinedModes.insert_or_assign(name, smode);
                            break;
                        }
                    } else {
                        found = true;
                        break;
                    }
                }
            }
        }
    } else {
        for (const ModeInfo &info : inModes) {
            const std::string name = std::string(info.name);

            if (smode.starts_with(name)) {
                if (!info.options.empty()) {
                    if (std::ranges::find(info.options, smode.substr(name.length() + 1)) != info.options.end()) {
                        found = true;

                        if (outDefinedModes.contains(name)) {
                            if (isStencil) {
                                SetError(std::format("Redefinition of stencil mode: '{}'. The "
                                                     "'{}' mode has already been set to '{}'.",
                                                     smode, name, outDefinedModes[name]));
                            } else {
                                SetError(std::format("Redefinition of render mode: '{}'. The '{}' "
                                                     "mode has already been set to '{}'.",
                                                     smode, name, outDefinedModes[name]));
                            }
                            return ShaderStatus::ParseError;
                        }
                        outDefinedModes.insert_or_assign(name, smode);
                        break;
                    }
                } else {
                    found = true;
                    break;
                }
            }
        }
    }

    if (!found) {
        if (isStencil) {
            SetError(std::format("Invalid stencil mode: '{}'.", smode));
        } else {
            SetError(std::format("Invalid render mode: '{}'.", smode));
        }
        return ShaderStatus::ParseError;
    }

    if (isStencil) {
        m_Shader->stencilModes.push_back(mode);
    } else {
        m_Shader->renderModes.push_back(mode);
    }

    return ShaderStatus::Ok;
}

// skips over whitespace and /* */ and // comments
static int GetFirstIdentPos(const std::string &code) {
    int idx = 0;

#define GETCHAR(mIdx) (((idx + mIdx) < std::ssize(code)) ? code[idx + mIdx] : char(0))

    while (true) {
        if (GETCHAR(0) == '/' && GETCHAR(1) == '/') {
            idx += 2;
            while (true) {
                if (GETCHAR(0) == 0) {
                    return 0;
                }
                if (GETCHAR(0) == '\n') {
                    idx++;
                    break; // loop
                }
                idx++;
            }
        } else if (GETCHAR(0) == '/' && GETCHAR(1) == '*') {
            idx += 2;
            while (true) {
                if (GETCHAR(0) == 0) {
                    return 0;
                }
                if (GETCHAR(0) == '*' && GETCHAR(1) == '/') {
                    idx += 2;
                    break; // loop
                }
                idx++;
            }
        } else {
            switch (GETCHAR(0)) {
            case ' ':
            case '\t':
            case '\r':
            case '\n': {
                idx++;
            } break; // switch
            default:
                return idx;
            }
        }
    }

#undef GETCHAR
}

std::string ShaderLanguage::GetShaderType(const std::string &code) {
    bool readingType = false;

    std::string curIdentifier;

    for (int i = GetFirstIdentPos(code); i < std::ssize(code); i++) {
        if (code[i] == ';') {
            break;

        } else if (code[i] <= 32) {
            if (!curIdentifier.empty()) {
                if (!readingType) {
                    if (curIdentifier != "shader_type") {
                        return std::string();
                    }

                    readingType = true;
                    curIdentifier = std::string();
                } else {
                    return curIdentifier;
                }
            }
        } else {
            curIdentifier += std::string(1, code[i]);
        }
    }

    if (readingType) {
        return curIdentifier;
    }

    return std::string();
}

bool ShaderLanguage::IsBuiltinVecConstructor(const std::string &name) {
    int i = 0;
    while (m_BuiltinVectorizedConstructors[i].name) {
        if (name == m_BuiltinVectorizedConstructors[i].name) {
            return true;
        }
        i++;
    }
    return false;
}

bool ShaderLanguage::IsBuiltinFuncOutParameter(const std::string &name, int param) {
    int i = 0;
    while (m_BuiltinFuncOutArgs[i].name) {
        if (name == m_BuiltinFuncOutArgs[i].name) {
            for (int j = 0; j < BuiltinFuncOutArgs::MAX_ARGS; j++) {
                int arg = m_BuiltinFuncOutArgs[i].arguments[j];
                if (arg == param) {
                    return true;
                }
                if (arg < 0) {
                    return false;
                }
            }
        }
        i++;
    }
    return false;
}

void ShaderLanguage::CheckWarningAccums() {
    for (const auto &E : m_WarningsCheckMap2) {
        for (const auto &T : *E.second) {
            for (const auto &U : T.second) {
                if (!U.second.used) {
                    AddWarning(E.first, U.second.declLine, U.first);
                }
            }
        }
    }
    for (const auto &E : m_WarningsCheckMap) {
        for (const auto &U : (*E.second)) {
            if (!U.second.used) {
                AddWarning(E.first, U.second.declLine, U.first);
            }
        }
    }
}

void ShaderLanguage::EnableWarningChecking(bool enabled) { m_CheckWarnings = enabled; }

bool ShaderLanguage::IsWarningCheckingEnabled() const { return m_CheckWarnings; }

void ShaderLanguage::SetWarningFlags(std::uint32_t flags) { m_WarningFlags = flags; }

std::uint32_t ShaderLanguage::GetWarningFlags() const { return m_WarningFlags; }

ShaderStatus ShaderLanguage::Compile(const std::string &code, const ShaderCompileInfo &info) {
    Clear();
    m_IsShaderInc = info.isInclude;

    m_Code = code;
    m_GlobalShaderUniformGetTypeFunc = info.globalShaderUniformTypeFunc;

    m_VaryingFunctionNames = info.varyingFunctionNames;
    m_BaseVaryingIndex = info.baseVaryingIndex;

    m_Nodes = nullptr;

    m_Shader = AllocNode<ShaderNode>();
    const ShaderStatus err =
        ParseShader(info.functions, info.renderModes, info.stencilModes, info.shaderTypes);

    if (m_CheckWarnings) {
        CheckWarningAccums();
    }

    return err;
}

#if RUNIC_DEVELOPMENT_BUILD
ShaderStatus ShaderLanguage::Complete(const std::string &code, const ShaderCompileInfo &info,
                                      std::list<EditorLanguage::CompletionOption> *outOptions,
                                      std::string &outCallHint) {
    Clear();
    m_IsShaderInc = info.isInclude;

    m_Code = code;
    m_VaryingFunctionNames = info.varyingFunctionNames;

    m_Nodes = nullptr;
    m_GlobalShaderUniformGetTypeFunc = info.globalShaderUniformTypeFunc;

    m_Shader = AllocNode<ShaderNode>();
    ParseShader(info.functions, info.renderModes, info.stencilModes, info.shaderTypes);

    // Adds context keywords.
    if (m_KeywordCompletionContext != CF_UNSPECIFIED) {
        constexpr int sz = std::size(m_KeywordList);
        for (int i = 0; i < sz; i++) {
            if (m_KeywordList[i].flags == CF_UNSPECIFIED) {
                break; // Ignore hint keywords (parsed below).
            }
            if (m_KeywordList[i].flags & m_KeywordCompletionContext) {
                if (std::ranges::find(m_KeywordList[i].excludedShaderTypes, m_ShaderTypeIdentifier) !=
                        m_KeywordList[i].excludedShaderTypes.end() ||
                    std::ranges::find(m_KeywordList[i].excludedFunctions, m_CurrentFunction) !=
                        m_KeywordList[i].excludedFunctions.end()) {
                    continue;
                }
                EditorLanguage::CompletionOption option(m_KeywordList[i].text, EditorLanguage::CompletionKind::KEYWORD);
                outOptions->push_back(option);
            }
        }
    }

    switch (m_CompletionType) {
    case COMPLETION_NONE: {
        // do nothing
        return ShaderStatus::Ok;
    } break;
    case COMPLETION_SHADER_TYPE: {
        for (const std::string &shaderType : info.shaderTypes) {
            EditorLanguage::CompletionOption option(shaderType, EditorLanguage::CompletionKind::PLAIN_TEXT);
            outOptions->push_back(option);
        }
        return ShaderStatus::Ok;
    } break;
    case COMPLETION_RENDER_MODE: {
        if (m_IsShaderInc) {
            for (int i = 0; i < SHADER_MAX; i++) {
                const std::vector<ModeInfo> modes = ShaderTypes::Get().GetModes(ShaderMode(i));

                for (std::size_t j = 0; j < modes.size(); j++) {
                    const ModeInfo &modeInfo = modes[j];

                    if (!modeInfo.options.empty()) {
                        bool found = false;

                        for (std::size_t k = 0; k < modeInfo.options.size(); k++) {
                            if (std::ranges::find(m_Shader->renderModes,
                                                  modeInfo.name + kModeOptionSeparator + modeInfo.options[k]) !=
                                m_Shader->renderModes.end()) {
                                found = true;
                            }
                        }

                        if (!found) {
                            for (std::size_t k = 0; k < modeInfo.options.size(); k++) {
                                EditorLanguage::CompletionOption option(modeInfo.name + kModeOptionSeparator +
                                                                            modeInfo.options[k],
                                                                        EditorLanguage::CompletionKind::PLAIN_TEXT);
                                outOptions->push_back(option);
                            }
                        }
                    } else {
                        const std::string name = modeInfo.name;

                        if (std::ranges::find(m_Shader->renderModes, name) == m_Shader->renderModes.end()) {
                            EditorLanguage::CompletionOption option(name, EditorLanguage::CompletionKind::PLAIN_TEXT);
                            outOptions->push_back(option);
                        }
                    }
                }
            }
        } else {
            for (std::size_t i = 0; i < info.renderModes.size(); i++) {
                const ModeInfo &modeInfo = info.renderModes[i];

                if (!modeInfo.options.empty()) {
                    bool found = false;

                    for (std::size_t j = 0; j < modeInfo.options.size(); j++) {
                        if (std::ranges::find(m_Shader->renderModes,
                                              modeInfo.name + kModeOptionSeparator + modeInfo.options[j]) !=
                            m_Shader->renderModes.end()) {
                            found = true;
                        }
                    }

                    if (!found) {
                        for (std::size_t j = 0; j < modeInfo.options.size(); j++) {
                            EditorLanguage::CompletionOption option(modeInfo.name + kModeOptionSeparator +
                                                                        modeInfo.options[j],
                                                                    EditorLanguage::CompletionKind::PLAIN_TEXT);
                            outOptions->push_back(option);
                        }
                    }
                } else {
                    const std::string name = modeInfo.name;

                    if (std::ranges::find(m_Shader->renderModes, name) == m_Shader->renderModes.end()) {
                        EditorLanguage::CompletionOption option(name, EditorLanguage::CompletionKind::PLAIN_TEXT);
                        outOptions->push_back(option);
                    }
                }
            }
        }

        return ShaderStatus::Ok;
    } break;
    case COMPLETION_STENCIL_MODE: {
        if (m_IsShaderInc) {
            for (int i = 0; i < SHADER_MAX; i++) {
                const std::vector<ModeInfo> modes = ShaderTypes::Get().GetStencilModes(ShaderMode(i));

                for (const ModeInfo &modeInfo : modes) {
                    if (!modeInfo.options.empty()) {
                        bool found = false;

                        for (const std::string &option : modeInfo.options) {
                            if (std::ranges::find(m_Shader->stencilModes, modeInfo.name + kModeOptionSeparator +
                                                                              option) != m_Shader->stencilModes.end()) {
                                found = true;
                            }
                        }

                        if (!found) {
                            for (const std::string &option : modeInfo.options) {
                                EditorLanguage::CompletionOption completionOption(
                                    modeInfo.name + kModeOptionSeparator + option,
                                    EditorLanguage::CompletionKind::PLAIN_TEXT);
                                outOptions->push_back(completionOption);
                            }
                        }
                    } else {
                        const std::string name = modeInfo.name;

                        if (std::ranges::find(m_Shader->stencilModes, name) == m_Shader->stencilModes.end()) {
                            EditorLanguage::CompletionOption option(name, EditorLanguage::CompletionKind::PLAIN_TEXT);
                            outOptions->push_back(option);
                        }
                    }
                }
            }
        } else {
            for (const ModeInfo &modeInfo : info.stencilModes) {
                if (!modeInfo.options.empty()) {
                    bool found = false;

                    for (const std::string &option : modeInfo.options) {
                        if (std::ranges::find(m_Shader->stencilModes, modeInfo.name + kModeOptionSeparator + option) !=
                            m_Shader->stencilModes.end()) {
                            found = true;
                        }
                    }

                    if (!found) {
                        for (const std::string &option : modeInfo.options) {
                            EditorLanguage::CompletionOption completionOption(
                                modeInfo.name + kModeOptionSeparator + option,
                                EditorLanguage::CompletionKind::PLAIN_TEXT);
                            outOptions->push_back(completionOption);
                        }
                    }
                } else {
                    const std::string name = modeInfo.name;

                    if (std::ranges::find(m_Shader->stencilModes, name) == m_Shader->stencilModes.end()) {
                        EditorLanguage::CompletionOption option(name, EditorLanguage::CompletionKind::PLAIN_TEXT);
                        outOptions->push_back(option);
                    }
                }
            }
        }

        return ShaderStatus::Ok;
    } break;
    case COMPLETION_STRUCT: {
        if (m_Shader->structs.contains(m_CompletionStruct)) {
            StructNode *node = m_Shader->structs[m_CompletionStruct].shaderStruct;
            for (ShaderLanguage::MemberNode *member : node->members) {
                EditorLanguage::CompletionOption option(member->name, EditorLanguage::CompletionKind::MEMBER_VARIABLE);
                outOptions->push_back(option);
            }
        }

        return ShaderStatus::Ok;
    } break;
    case COMPLETION_MAIN_FUNCTION: {
        for (const auto &E : info.functions) {
            if (!E.second.mainFunction) {
                continue;
            }
            bool found = false;
            for (std::size_t i = 0; i < m_Shader->vfunctions.size(); i++) {
                if (m_Shader->vfunctions[i].name == E.first) {
                    found = true;
                    break;
                }
            }
            if (found) {
                continue;
            }
            EditorLanguage::CompletionOption option(E.first, EditorLanguage::CompletionKind::FUNCTION);
            outOptions->push_back(option);
        }

        return ShaderStatus::Ok;
    } break;
    case COMPLETION_IDENTIFIER:
    case COMPLETION_FUNCTION_CALL: {
        bool compIdent = m_CompletionType == COMPLETION_IDENTIFIER;
        // Godot's HashMap keeps the first insertion's place; the parser's maps here are unordered, so the options are
        // kept by name (the editor sorts them anyway).
        std::map<std::string, EditorLanguage::CompletionKind> matches;
        std::string skipFunction;
        BlockNode *block = m_CompletionBlock;

        // Godot's built-ins of a function: a member, or a constant when the built-in is one.
        const auto insertBuiltIns = [&matches](const FunctionInfo &function) {
            for (const auto &E : function.builtIns) {
                EditorLanguage::CompletionKind kind = EditorLanguage::CompletionKind::MEMBER_VARIABLE;
                if (E.second.constant) {
                    kind = EditorLanguage::CompletionKind::CONSTANT;
                }
                matches.insert_or_assign(E.first, kind);
            }
        };

        if (m_CompletionClass == TAG_GLOBAL) {
            while (block) {
                if (compIdent) {
                    for (const auto &E : block->variables) {
                        if (E.second.line < m_CompletionLine) {
                            matches.insert_or_assign(E.first, EditorLanguage::CompletionKind::VARIABLE);
                        }
                    }
                }

                if (block->parentFunction) {
                    if (compIdent) {
                        for (std::size_t i = 0; i < block->parentFunction->arguments.size(); i++) {
                            matches.insert_or_assign(block->parentFunction->arguments[i].name,
                                                     EditorLanguage::CompletionKind::VARIABLE);
                        }
                    }
                    skipFunction = block->parentFunction->name;
                }
                block = block->parentBlock;
            }

            if (compIdent) {
                if (m_IsShaderInc) {
                    for (int i = 0; i < SHADER_MAX; i++) {
                        const std::unordered_map<std::string, ShaderLanguage::FunctionInfo> &functions =
                            ShaderTypes::Get().GetFunctions(ShaderMode(i));

                        if (functions.contains(kGlobalFunction)) {
                            insertBuiltIns(functions.at(kGlobalFunction));
                        }

                        if (functions.contains(kConstantsFunction)) {
                            insertBuiltIns(functions.at(kConstantsFunction));
                        }

                        if (!skipFunction.empty() && functions.contains(skipFunction)) {
                            insertBuiltIns(functions.at(skipFunction));
                        }
                    }
                } else {
                    if (info.functions.contains(kGlobalFunction)) {
                        insertBuiltIns(info.functions.at(kGlobalFunction));
                    }

                    if (info.functions.contains(kConstantsFunction)) {
                        insertBuiltIns(info.functions.at(kConstantsFunction));
                    }

                    if (!skipFunction.empty() && info.functions.contains(skipFunction)) {
                        insertBuiltIns(info.functions.at(skipFunction));
                    }
                }

                for (const auto &E : m_Shader->constants) {
                    matches.insert_or_assign(E.first, EditorLanguage::CompletionKind::CONSTANT);
                }
                for (const auto &E : m_Shader->varyings) {
                    matches.insert_or_assign(E.first, EditorLanguage::CompletionKind::VARIABLE);
                }
                for (const auto &E : m_Shader->uniforms) {
                    matches.insert_or_assign(E.first, EditorLanguage::CompletionKind::MEMBER_VARIABLE);
                }
            }

            for (std::size_t i = 0; i < m_Shader->vfunctions.size(); i++) {
                if (!m_Shader->vfunctions[i].callable || m_Shader->vfunctions[i].name == skipFunction) {
                    continue;
                }
                matches.insert_or_assign(m_Shader->vfunctions[i].rname, EditorLanguage::CompletionKind::FUNCTION);
            }

            int idx = 0;
            bool lowEnd = kLowEndRenderer;

            if (m_Stages) {
                // Stage functions can be used in custom functions as well, that why need to check them all.
                for (const auto &E : *m_Stages) {
                    for (const auto &F : E.second.stageFunctions) {
                        if (F.second.skipFunction == skipFunction && m_Stages->contains(skipFunction)) {
                            continue;
                        }
                        matches.insert_or_assign(F.first, EditorLanguage::CompletionKind::FUNCTION);
                    }
                }
            }

            while (m_BuiltinFuncDefs[idx].name) {
                if ((lowEnd && m_BuiltinFuncDefs[idx].highEnd) ||
                    CheckRestrictedFunc(m_BuiltinFuncDefs[idx].name, skipFunction)) {
                    idx++;
                    continue;
                }

                matches.insert_or_assign(m_BuiltinFuncDefs[idx].name, EditorLanguage::CompletionKind::FUNCTION);
                idx++;
            }

        } else { // sub-class
            int idx = 0;
            bool lowEnd = kLowEndRenderer;

            while (m_BuiltinFuncDefs[idx].name) {
                if (lowEnd && m_BuiltinFuncDefs[idx].highEnd) {
                    idx++;
                    continue;
                }
                if (m_BuiltinFuncDefs[idx].tag == m_CompletionClass) {
                    matches.insert_or_assign(m_BuiltinFuncDefs[idx].name, EditorLanguage::CompletionKind::FUNCTION);
                }
                idx++;
            }
        }

        for (const auto &E : matches) {
            EditorLanguage::CompletionOption option(E.first, E.second);
            if (E.second == EditorLanguage::CompletionKind::FUNCTION) {
                option.insertText += kArgumentsOpen;
            }
            outOptions->push_back(option);
        }

        return ShaderStatus::Ok;
    } break;
    case COMPLETION_CALL_ARGUMENTS: {
        std::string blockFunction;
        BlockNode *block = m_CompletionBlock;
        std::string calltip;

        while (block) {
            if (block->parentFunction) {
                blockFunction = block->parentFunction->name;
            }
            block = block->parentBlock;
        }

        for (int i = 0, overloadIndex = 0; i < std::ssize(m_Shader->vfunctions); i++) {
            if (!m_Shader->vfunctions[i].callable || m_Shader->vfunctions[i].rname != m_CompletionFunction) {
                continue;
            }

            if (m_Shader->vfunctions[i].function->returnType == TYPE_STRUCT) {
                calltip += m_Shader->vfunctions[i].function->returnStructName;
            } else {
                calltip += GetDatatypeName(m_Shader->vfunctions[i].function->returnType);
            }

            if (m_Shader->vfunctions[i].function->returnArraySize > 0) {
                calltip += "[";
                calltip += std::to_string(m_Shader->vfunctions[i].function->returnArraySize);
                calltip += "]";
            }

            calltip += " ";
            calltip += m_Shader->vfunctions[i].rname;
            calltip += "(";

            for (int j = 0; j < std::ssize(m_Shader->vfunctions[i].function->arguments); j++) {
                if (j > 0) {
                    calltip += ", ";
                } else {
                    calltip += " ";
                }

                if (j == m_CompletionArgument) {
                    calltip += kCallHintArgumentMark;
                }

                if (m_Shader->vfunctions[i].function->arguments[j].isConst) {
                    calltip += "const ";
                }

                if (m_Shader->vfunctions[i].function->arguments[j].qualifier !=
                    ArgumentQualifier::ARGUMENT_QUALIFIER_IN) {
                    if (m_Shader->vfunctions[i].function->arguments[j].qualifier ==
                        ArgumentQualifier::ARGUMENT_QUALIFIER_OUT) {
                        calltip += "out ";
                    } else { // ArgumentQualifier::ARGUMENT_QUALIFIER_INOUT
                        calltip += "inout ";
                    }
                }

                if (m_Shader->vfunctions[i].function->arguments[j].type == TYPE_STRUCT) {
                    calltip += m_Shader->vfunctions[i].function->arguments[j].structName;
                } else {
                    calltip += GetDatatypeName(m_Shader->vfunctions[i].function->arguments[j].type);
                }
                calltip += " ";
                calltip += m_Shader->vfunctions[i].function->arguments[j].name;

                if (m_Shader->vfunctions[i].function->arguments[j].arraySize > 0) {
                    calltip += "[";
                    calltip += std::to_string(m_Shader->vfunctions[i].function->arguments[j].arraySize);
                    calltip += "]";
                }

                if (j == m_CompletionArgument) {
                    calltip += kCallHintArgumentMark;
                }
            }

            if (!m_Shader->vfunctions[i].function->arguments.empty()) {
                calltip += " ";
            }
            calltip += ")";

            if (overloadIndex < m_FunctionOverloadCount[m_Shader->vfunctions[i].rname]) {
                overloadIndex++;
                calltip += "\n";
                continue;
            }

            outCallHint = calltip;
            return ShaderStatus::Ok;
        }

        if (m_Stages) {
            // Stage functions can be used in custom functions as well, that why need to check them all.
            for (const auto &S : *m_Stages) {
                for (const auto &E : S.second.stageFunctions) {
                    // No need to check for the skip function here.
                    if (m_CompletionFunction != E.first) {
                        continue;
                    }

                    calltip += GetDatatypeName(E.second.returnType);
                    calltip += " ";
                    calltip += E.first;
                    calltip += "(";

                    for (int i = 0; i < std::ssize(E.second.arguments); i++) {
                        if (i > 0) {
                            calltip += ", ";
                        } else {
                            calltip += " ";
                        }

                        if (i == m_CompletionArgument) {
                            calltip += kCallHintArgumentMark;
                        }

                        calltip += GetDatatypeName(E.second.arguments[i].type);
                        calltip += " ";
                        calltip += E.second.arguments[i].name;

                        if (i == m_CompletionArgument) {
                            calltip += kCallHintArgumentMark;
                        }
                    }

                    if (!E.second.arguments.empty()) {
                        calltip += " ";
                    }
                    calltip += ")";

                    outCallHint = calltip;
                    return ShaderStatus::Ok;
                }
            }
        }

        int idx = 0;
        bool lowEnd = kLowEndRenderer;

        while (m_BuiltinFuncDefs[idx].name) {
            if ((lowEnd && m_BuiltinFuncDefs[idx].highEnd) ||
                CheckRestrictedFunc(m_BuiltinFuncDefs[idx].name, blockFunction)) {
                idx++;
                continue;
            }

            int idx2 = 0;
            std::unordered_set<int> outArgs;
            while (m_BuiltinFuncOutArgs[idx2].name != nullptr) {
                if (std::string_view(m_BuiltinFuncOutArgs[idx2].name) == m_BuiltinFuncDefs[idx].name) {
                    for (int i = 0; i < BuiltinFuncOutArgs::MAX_ARGS; i++) {
                        int arg = m_BuiltinFuncOutArgs[idx2].arguments[i];
                        if (arg == kOutArgumentsEnd) {
                            break;
                        }
                        outArgs.insert(arg);
                    }
                    break;
                }
                idx2++;
            }

            if (m_CompletionFunction == m_BuiltinFuncDefs[idx].name) {
                if (m_BuiltinFuncDefs[idx].tag != m_CompletionClass) {
                    idx++;
                    continue;
                }

                if (!calltip.empty()) {
                    calltip += "\n";
                }

                calltip += GetDatatypeName(m_BuiltinFuncDefs[idx].rettype);
                calltip += " ";
                calltip += m_BuiltinFuncDefs[idx].name;
                calltip += "(";

                bool foundArg = false;
                for (int i = 0; i < BuiltinFuncDef::MAX_ARGS - 1; i++) {
                    if (m_BuiltinFuncDefs[idx].args[i] == TYPE_VOID) {
                        break;
                    }

                    if (i > 0) {
                        calltip += ", ";
                    } else {
                        calltip += " ";
                    }

                    if (i == m_CompletionArgument) {
                        calltip += kCallHintArgumentMark;
                    }

                    if (outArgs.contains(i)) {
                        calltip += "out ";
                    }

                    calltip += GetDatatypeName(m_BuiltinFuncDefs[idx].args[i]);

                    const char *argNameText = m_BuiltinFuncDefs[idx].argsNames[i];
                    std::string argName = argNameText ? std::string(argNameText) : std::string();
                    if (!argName.empty()) {
                        calltip += " ";
                        calltip += argName;
                    }

                    if (i == m_CompletionArgument) {
                        calltip += kCallHintArgumentMark;
                    }

                    foundArg = true;
                }

                if (foundArg) {
                    calltip += " ";
                }
                calltip += ")";
            }
            idx++;
        }

        outCallHint = calltip;

        return ShaderStatus::Ok;

    } break;
    case COMPLETION_INDEX: {
        const char colv[kVec4Components] = {'r', 'g', 'b', 'a'};
        const char coordv[kVec4Components] = {'x', 'y', 'z', 'w'};
        const char coordt[kVec4Components] = {'s', 't', 'p', 'q'};
        const std::string themeColorNames[kVec4Components] = {"axis_x_color", "axis_y_color", "axis_z_color",
                                                              "axis_w_color"};

        int limit = 0;

        switch (m_CompletionBase) {
        case TYPE_BVEC2:
        case TYPE_IVEC2:
        case TYPE_UVEC2:
        case TYPE_VEC2: {
            limit = kVec2Components;

        } break;
        case TYPE_BVEC3:
        case TYPE_IVEC3:
        case TYPE_UVEC3:
        case TYPE_VEC3: {
            limit = kVec3Components;

        } break;
        case TYPE_BVEC4:
        case TYPE_IVEC4:
        case TYPE_UVEC4:
        case TYPE_VEC4: {
            limit = kVec4Components;

        } break;
        default: {
        }
        }

        for (int i = 0; i < limit; i++) {
            outOptions->push_back(
                EditorLanguage::CompletionOption(std::string(1, colv[i]), EditorLanguage::CompletionKind::PLAIN_TEXT,
                                                 EditorLanguage::CompletionLocation::OTHER, themeColorNames[i]));
            outOptions->push_back(
                EditorLanguage::CompletionOption(std::string(1, coordv[i]), EditorLanguage::CompletionKind::PLAIN_TEXT,
                                                 EditorLanguage::CompletionLocation::OTHER, themeColorNames[i]));
            outOptions->push_back(
                EditorLanguage::CompletionOption(std::string(1, coordt[i]), EditorLanguage::CompletionKind::PLAIN_TEXT,
                                                 EditorLanguage::CompletionLocation::OTHER, themeColorNames[i]));
        }

    } break;
    case COMPLETION_HINT: {
        if (m_CompletionBase == DataType::TYPE_VEC3 || m_CompletionBase == DataType::TYPE_VEC4) {
            if (m_CurrentUniformHint == ShaderNode::Uniform::HINT_NONE) {
                EditorLanguage::CompletionOption option(kSourceColorHint, EditorLanguage::CompletionKind::PLAIN_TEXT);
                outOptions->push_back(option);
                outOptions->push_back({kColorConversionDisabledHint, EditorLanguage::CompletionKind::PLAIN_TEXT});
            }
        } else if ((m_CompletionBase == DataType::TYPE_INT || m_CompletionBase == DataType::TYPE_FLOAT) &&
                   !m_CompletionBaseArray) {
            if (m_CurrentUniformHint == ShaderNode::Uniform::HINT_NONE) {
                std::vector<std::string> options;

                if (m_CompletionBase == DataType::TYPE_INT) {
                    options.push_back(kIntRangeHintText);
                    options.push_back(kIntEnumHintText);
                } else {
                    options.push_back(kFloatRangeHintText);
                }

                for (const std::string &optionText : options) {
                    std::string hintName = optionText.substr(0, optionText.find(kArgumentsOpen));
                    EditorLanguage::CompletionOption option(hintName, EditorLanguage::CompletionKind::PLAIN_TEXT);
                    option.insertText = optionText;
                    outOptions->push_back(option);
                }
            }
        } else if ((int(m_CompletionBase) > int(TYPE_MAT4) && int(m_CompletionBase) < int(TYPE_STRUCT))) {
            std::vector<std::string> options;
            if (m_CurrentUniformFilter == FILTER_DEFAULT) {
                options.insert(options.end(), std::begin(kFilterHints), std::end(kFilterHints));
            }
            if (m_CurrentUniformRepeat == REPEAT_DEFAULT) {
                options.insert(options.end(), std::begin(kRepeatHints), std::end(kRepeatHints));
            }
            if (m_CompletionBaseArray) {
                if (m_CurrentUniformHint == ShaderNode::Uniform::HINT_NONE) {
                    options.push_back(kSourceColorHint);
                }
            } else {
                if (m_CurrentUniformHint == ShaderNode::Uniform::HINT_NONE) {
                    options.insert(options.end(), std::begin(kSamplerHints), std::end(kSamplerHints));
                }
            }

            for (std::size_t i = 0; i < options.size(); i++) {
                EditorLanguage::CompletionOption option(options[i], EditorLanguage::CompletionKind::PLAIN_TEXT);
                outOptions->push_back(option);
            }
        }
        if (!m_CompletionBaseArray && !m_CurrentUniformInstanceIndexDefined) {
            EditorLanguage::CompletionOption option(kInstanceIndexHint, EditorLanguage::CompletionKind::PLAIN_TEXT);
            option.insertText = kInstanceIndexHintText;
            outOptions->push_back(option);
        }
        if (m_CurrentPropertyUsage & PROPERTY_USAGE_STORAGE) {
            outOptions->push_back({kNoStorageHint, EditorLanguage::CompletionKind::PLAIN_TEXT});
        }
        if (m_CurrentPropertyUsage & PROPERTY_USAGE_EDITOR) {
            outOptions->push_back({kNoEditorHint, EditorLanguage::CompletionKind::PLAIN_TEXT});
        }
    } break;
    }

    return ShaderStatus::ParseError;
}
#endif // RUNIC_DEVELOPMENT_BUILD

std::string ShaderLanguage::GetErrorText() { return m_ErrorStr; }

std::vector<ShaderLanguage::FilePosition> ShaderLanguage::GetIncludePositions() {
    return m_IncludePositions;
}

int ShaderLanguage::GetErrorLine() { return m_ErrorLine; }

ShaderLanguage::ShaderNode *ShaderLanguage::GetShader() { return m_Shader; }

ShaderLanguage::ShaderLanguage() {
    m_Nodes = nullptr;
    m_CompletionClass = TAG_GLOBAL;


    m_WarningsCheckMap.insert_or_assign(ShaderWarning::UNUSED_CONSTANT, &m_UsedConstants);
    m_WarningsCheckMap.insert_or_assign(ShaderWarning::UNUSED_FUNCTION, &m_UsedFunctions);
    m_WarningsCheckMap.insert_or_assign(ShaderWarning::UNUSED_STRUCT, &m_UsedStructs);
    m_WarningsCheckMap.insert_or_assign(ShaderWarning::UNUSED_UNIFORM, &m_UsedUniforms);
    m_WarningsCheckMap.insert_or_assign(ShaderWarning::UNUSED_VARYING, &m_UsedVaryings);

    m_WarningsCheckMap2.insert_or_assign(ShaderWarning::UNUSED_LOCAL_VARIABLE, &m_UsedLocalVars);
}

ShaderLanguage::~ShaderLanguage() { Clear(); }

} // namespace Runic::Renderer::Detail
