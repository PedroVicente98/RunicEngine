/**************************************************************************/
/*  shader_expression.h                                                   */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), servers/rendering/shader_expression.h;
// rewritten in Runic types.
#pragma once

// The condition of a preprocessor #if or #elif, evaluated once its macros are expanded (REN-2).
// Godot's ShaderExpression is the tokenizer of a general Expression (core/math/expression), which
// evaluates Variants; here the same tokens feed an evaluator of 64-bit integers, with Expression's
// operator priorities. Floating-point numbers are refused, as Godot refuses them.

#include "Shaders/ShaderCommon.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace Runic::Renderer::Detail {

class ShaderExpression {
  public:
    // Evaluates expression; on success outValue holds the result (a comparison or a boolean is 1 or
    // 0).
    ShaderStatus Evaluate(std::string_view expression, std::int64_t &outValue);
    const std::string &GetErrorText() const { return m_ErrorText; }

  private:
    enum TokenType : std::uint8_t {
        TK_PARENTHESIS_OPEN,
        TK_PARENTHESIS_CLOSE,
        TK_IDENTIFIER,
        TK_CONSTANT,
        TK_OP_EQUAL,
        TK_OP_NOT_EQUAL,
        TK_OP_LESS,
        TK_OP_LESS_EQUAL,
        TK_OP_GREATER,
        TK_OP_GREATER_EQUAL,
        TK_OP_AND,
        TK_OP_OR,
        TK_OP_NOT,
        TK_OP_ADD,
        TK_OP_SUB,
        TK_OP_MUL,
        TK_OP_DIV,
        TK_OP_MOD,
        TK_OP_SHIFT_LEFT,
        TK_OP_SHIFT_RIGHT,
        TK_OP_BIT_AND,
        TK_OP_BIT_OR,
        TK_OP_BIT_XOR,
        TK_OP_BIT_INVERT,
        TK_EOF,
        TK_ERROR,
    };

    struct Token {
        TokenType type = TK_EOF;
        std::int64_t value = 0;
        std::string identifier;
    };

    static int BinaryPriority(TokenType type);
    ShaderStatus GetToken(Token &outToken);
    ShaderStatus Advance();
    ShaderStatus ParseExpression(int maxPriority, std::int64_t &outValue);
    ShaderStatus ParsePrimary(std::int64_t &outValue);
    void SetError(std::string error);

    std::string_view m_Expression;
    std::size_t m_Offset = 0;
    Token m_Token;
    std::string m_ErrorText;
};

} // namespace Runic::Renderer::Detail
