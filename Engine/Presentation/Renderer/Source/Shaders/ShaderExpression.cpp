/**************************************************************************/
/*  shader_expression.cpp                                                 */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), servers/rendering/shader_expression.cpp; rewritten in Runic types.
#include "Shaders/ShaderExpression.hpp"

#include <cctype>
#include <charconv>
#include <format>
#include <optional>

namespace Runic::Renderer::Detail {

namespace {

constexpr char kEndOfText = '\0';
constexpr char kLastControlCharacter = ' ';
constexpr int kHexBase = 16;
constexpr int kBinaryBase = 2;
constexpr int kDecimalBase = 10;
constexpr std::size_t kRadixPrefixLength = 2; // "0x" or "0b"
constexpr std::int64_t kFalse = 0;
constexpr std::int64_t kTrue = 1;
constexpr std::int64_t kValueBits = 64;
constexpr std::int64_t kMinusOne = -1;
constexpr std::int64_t kNoRemainder = 0;

// Integer arithmetic wraps, as Godot's int64 Variant does in practice, without signed overflow.
std::uint64_t Bits(std::int64_t value) { return static_cast<std::uint64_t>(value); }
std::int64_t Wrap(std::uint64_t bits) { return static_cast<std::int64_t>(bits); }

// Godot Expression's operator priorities: the lower binds tighter. The loosest is a whole
// expression.
constexpr int kPriorityBitInvert = 1;
constexpr int kPriorityNegate = 2;
constexpr int kPriorityMultiply = 3;
constexpr int kPriorityAdd = 4;
constexpr int kPriorityShift = 5;
constexpr int kPriorityBitAnd = 6;
constexpr int kPriorityBitXor = 7;
constexpr int kPriorityBitOr = 8;
constexpr int kPriorityCompare = 9;
constexpr int kPriorityNot = 12;
constexpr int kPriorityAnd = 13;
constexpr int kPriorityOr = 14;
constexpr int kPriorityWhole = kPriorityOr;
constexpr int kNoBinaryOperator = kPriorityWhole + 1;

bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsBinaryDigit(char c) { return c == '0' || c == '1'; }
bool IsHexDigit(char c) { return IsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
bool IsIdentifierStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool IsIdentifierContinue(char c) { return IsIdentifierStart(c) || IsDigit(c); }

} // namespace

void ShaderExpression::SetError(std::string error) {
    if (m_ErrorText.empty()) {
        m_ErrorText = std::move(error);
    }
}

ShaderStatus ShaderExpression::GetToken(Token &outToken) {
    const auto getChar = [this]() {
        return m_Offset >= m_Expression.size() ? kEndOfText : m_Expression[m_Offset++];
    };
    const auto peekChar = [this]() {
        return m_Offset >= m_Expression.size() ? kEndOfText : m_Expression[m_Offset];
    };
    outToken = Token{};
    while (true) {
        char cchar = getChar();
        bool invalidCharacter = false;

        switch (cchar) {
        case kEndOfText:
            outToken.type = TK_EOF;
            return ShaderStatus::Ok;
        case '(':
            outToken.type = TK_PARENTHESIS_OPEN;
            return ShaderStatus::Ok;
        case ')':
            outToken.type = TK_PARENTHESIS_CLOSE;
            return ShaderStatus::Ok;
        case '=':
            if (getChar() == '=') {
                outToken.type = TK_OP_EQUAL;
                return ShaderStatus::Ok;
            }
            SetError("Expected '='.");
            outToken.type = TK_ERROR;
            return ShaderStatus::ParseError;
        case '!':
            if (peekChar() == '=') {
                outToken.type = TK_OP_NOT_EQUAL;
                m_Offset++;
            } else {
                outToken.type = TK_OP_NOT;
            }
            return ShaderStatus::Ok;
        case '>':
            if (peekChar() == '=') {
                outToken.type = TK_OP_GREATER_EQUAL;
                m_Offset++;
            } else if (peekChar() == '>') {
                outToken.type = TK_OP_SHIFT_RIGHT;
                m_Offset++;
            } else {
                outToken.type = TK_OP_GREATER;
            }
            return ShaderStatus::Ok;
        case '<':
            if (peekChar() == '=') {
                outToken.type = TK_OP_LESS_EQUAL;
                m_Offset++;
            } else if (peekChar() == '<') {
                outToken.type = TK_OP_SHIFT_LEFT;
                m_Offset++;
            } else {
                outToken.type = TK_OP_LESS;
            }
            return ShaderStatus::Ok;
        case '+':
            outToken.type = TK_OP_ADD;
            return ShaderStatus::Ok;
        case '-':
            outToken.type = TK_OP_SUB;
            return ShaderStatus::Ok;
        case '/':
            outToken.type = TK_OP_DIV;
            return ShaderStatus::Ok;
        case '*':
            outToken.type = TK_OP_MUL;
            return ShaderStatus::Ok;
        case '%':
            outToken.type = TK_OP_MOD;
            return ShaderStatus::Ok;
        case '&':
            if (peekChar() == '&') {
                outToken.type = TK_OP_AND;
                m_Offset++;
            } else {
                outToken.type = TK_OP_BIT_AND;
            }
            return ShaderStatus::Ok;
        case '|':
            if (peekChar() == '|') {
                outToken.type = TK_OP_OR;
                m_Offset++;
            } else {
                outToken.type = TK_OP_BIT_OR;
            }
            return ShaderStatus::Ok;
        // Godot breaks out of the switch on '^' and '~' and so reads past them, losing the
        // operator; here they are tokens.
        case '^':
            outToken.type = TK_OP_BIT_XOR;
            return ShaderStatus::Ok;
        case '~':
            outToken.type = TK_OP_BIT_INVERT;
            return ShaderStatus::Ok;
        case '{':
        case '}':
        case '[':
        case ']':
        case ',':
        case ':':
        case '$':
        case '\'':
        case '"':
            invalidCharacter = true;
            break;
        default: {
            if (static_cast<unsigned char>(cchar) <= kLastControlCharacter) {
                break; // whitespace
            }
            if (IsDigit(cchar)) {
                // A number: decimal, 0x hexadecimal or 0b binary. A '.' or an exponent makes it a
                // floating-point number, which the preprocessor refuses.
                const std::size_t start = m_Offset - 1;
                int base = kDecimalBase;
                const char second = peekChar();
                if (cchar == '0' && (second == 'x' || second == 'X')) {
                    base = kHexBase;
                } else if (cchar == '0' && (second == 'b' || second == 'B')) {
                    base = kBinaryBase;
                }
                std::size_t digitsStart = start;
                if (base != kDecimalBase) {
                    m_Offset++;
                    digitsStart = start + kRadixPrefixLength;
                }
                while (m_Offset < m_Expression.size()) {
                    const char c = m_Expression[m_Offset];
                    const bool digit = base == kHexBase      ? IsHexDigit(c)
                                       : base == kBinaryBase ? IsBinaryDigit(c)
                                                             : IsDigit(c);
                    if (!digit) {
                        break;
                    }
                    m_Offset++;
                }
                const char after = peekChar();
                if (base == kDecimalBase && (after == '.' || after == 'e' || after == 'E')) {
                    SetError("Floating-point number operations are not supported by the shader "
                             "preprocessor.");
                    outToken.type = TK_ERROR;
                    return ShaderStatus::ParseError;
                }
                const std::string_view digits =
                    m_Expression.substr(digitsStart, m_Offset - digitsStart);
                std::int64_t value = 0;
                const auto [end, error] =
                    std::from_chars(digits.data(), digits.data() + digits.size(), value, base);
                if (digits.empty() || error != std::errc{} ||
                    end != digits.data() + digits.size()) {
                    SetError("Invalid number.");
                    outToken.type = TK_ERROR;
                    return ShaderStatus::ParseError;
                }
                outToken.type = TK_CONSTANT;
                outToken.value = value;
                return ShaderStatus::Ok;
            }
            if (IsIdentifierStart(cchar)) {
                const std::size_t start = m_Offset - 1;
                while (IsIdentifierContinue(peekChar())) {
                    m_Offset++;
                }
                const std::string_view id = m_Expression.substr(start, m_Offset - start);
                if (id == "true") {
                    outToken.type = TK_CONSTANT;
                    outToken.value = kTrue;
                } else if (id == "false") {
                    outToken.type = TK_CONSTANT;
                    outToken.value = kFalse;
                } else {
                    outToken.type = TK_IDENTIFIER;
                    outToken.identifier = id;
                }
                return ShaderStatus::Ok;
            }
            invalidCharacter = true;
        }
        }
        if (invalidCharacter) {
            SetError("Unexpected character.");
            outToken.type = TK_ERROR;
            return ShaderStatus::ParseError;
        }
    }
}

// The priority of a binary operator token, or kNoBinaryOperator for any other token.
int ShaderExpression::BinaryPriority(TokenType type) {
    switch (type) {
    case TK_OP_MUL:
    case TK_OP_DIV:
    case TK_OP_MOD:
        return kPriorityMultiply;
    case TK_OP_ADD:
    case TK_OP_SUB:
        return kPriorityAdd;
    case TK_OP_SHIFT_LEFT:
    case TK_OP_SHIFT_RIGHT:
        return kPriorityShift;
    case TK_OP_BIT_AND:
        return kPriorityBitAnd;
    case TK_OP_BIT_XOR:
        return kPriorityBitXor;
    case TK_OP_BIT_OR:
        return kPriorityBitOr;
    case TK_OP_EQUAL:
    case TK_OP_NOT_EQUAL:
    case TK_OP_LESS:
    case TK_OP_LESS_EQUAL:
    case TK_OP_GREATER:
    case TK_OP_GREATER_EQUAL:
        return kPriorityCompare;
    case TK_OP_AND:
        return kPriorityAnd;
    case TK_OP_OR:
        return kPriorityOr;
    default:
        return kNoBinaryOperator;
    }
}

ShaderStatus ShaderExpression::Advance() { return GetToken(m_Token); }

ShaderStatus ShaderExpression::ParsePrimary(std::int64_t &outValue) {
    switch (m_Token.type) {
    case TK_CONSTANT:
        outValue = m_Token.value;
        return Advance();
    case TK_PARENTHESIS_OPEN: {
        ShaderStatus status = Advance();
        if (status == ShaderStatus::Ok) {
            status = ParseExpression(kPriorityWhole, outValue);
        }
        if (status != ShaderStatus::Ok) {
            return status;
        }
        if (m_Token.type != TK_PARENTHESIS_CLOSE) {
            SetError("Expected ')'.");
            return ShaderStatus::ParseError;
        }
        return Advance();
    }
    case TK_IDENTIFIER:
        SetError(std::format("Invalid identifier '{}' in the condition.", m_Token.identifier));
        return ShaderStatus::ParseError;
    case TK_EOF:
        SetError("Expected an expression.");
        return ShaderStatus::ParseError;
    default:
        SetError("Unexpected token in the condition.");
        return ShaderStatus::ParseError;
    }
}

// Precedence climbing over Godot Expression's priorities: the operand of a unary operator binds
// tighter than the operator, and binary operators of one priority group from the left.
ShaderStatus ShaderExpression::ParseExpression(int maxPriority, std::int64_t &outValue) {
    std::int64_t value = 0;
    const TokenType unary = m_Token.type;
    const int unaryPriority = unary == TK_OP_BIT_INVERT                    ? kPriorityBitInvert
                              : (unary == TK_OP_SUB || unary == TK_OP_ADD) ? kPriorityNegate
                              : unary == TK_OP_NOT                         ? kPriorityNot
                                                                           : kNoBinaryOperator;
    if (unaryPriority != kNoBinaryOperator) {
        if (unaryPriority > maxPriority) {
            SetError("Unexpected operator in the condition.");
            return ShaderStatus::ParseError;
        }
        ShaderStatus status = Advance();
        if (status == ShaderStatus::Ok) {
            status = ParseExpression(unaryPriority - 1, value);
        }
        if (status != ShaderStatus::Ok) {
            return status;
        }
        value = unary == TK_OP_BIT_INVERT ? ~value
                : unary == TK_OP_SUB      ? Wrap(-Bits(value))
                : unary == TK_OP_NOT      ? (value == kFalse ? kTrue : kFalse)
                                          : value;
    } else if (const ShaderStatus status = ParsePrimary(value); status != ShaderStatus::Ok) {
        return status;
    }

    while (true) {
        const TokenType op = m_Token.type;
        const int priority = BinaryPriority(op);
        if (priority > maxPriority) {
            break;
        }
        std::int64_t rhs = 0;
        ShaderStatus status = Advance();
        if (status == ShaderStatus::Ok) {
            status = ParseExpression(priority - 1, rhs);
        }
        if (status != ShaderStatus::Ok) {
            return status;
        }
        if ((op == TK_OP_DIV || op == TK_OP_MOD) && rhs == 0) {
            SetError("Division by zero error.");
            return ShaderStatus::ParseError;
        }
        if ((op == TK_OP_SHIFT_LEFT || op == TK_OP_SHIFT_RIGHT) && (rhs < 0 || rhs >= kValueBits)) {
            SetError("Invalid shift amount.");
            return ShaderStatus::ParseError;
        }
        const auto truth = [](bool b) { return b ? kTrue : kFalse; };
        switch (op) {
        case TK_OP_MUL:
            value = Wrap(Bits(value) * Bits(rhs));
            break;
        case TK_OP_DIV: // dividing by -1 negates, which wraps for the smallest value
            value = rhs == kMinusOne ? Wrap(-Bits(value)) : value / rhs;
            break;
        case TK_OP_MOD:
            value = rhs == kMinusOne ? kNoRemainder : value % rhs;
            break;
        case TK_OP_ADD:
            value = Wrap(Bits(value) + Bits(rhs));
            break;
        case TK_OP_SUB:
            value = Wrap(Bits(value) - Bits(rhs));
            break;
        case TK_OP_SHIFT_LEFT:
            value = Wrap(Bits(value) << rhs);
            break;
        case TK_OP_SHIFT_RIGHT:
            value >>= rhs;
            break;
        case TK_OP_BIT_AND:
            value &= rhs;
            break;
        case TK_OP_BIT_XOR:
            value ^= rhs;
            break;
        case TK_OP_BIT_OR:
            value |= rhs;
            break;
        case TK_OP_EQUAL:
            value = truth(value == rhs);
            break;
        case TK_OP_NOT_EQUAL:
            value = truth(value != rhs);
            break;
        case TK_OP_LESS:
            value = truth(value < rhs);
            break;
        case TK_OP_LESS_EQUAL:
            value = truth(value <= rhs);
            break;
        case TK_OP_GREATER:
            value = truth(value > rhs);
            break;
        case TK_OP_GREATER_EQUAL:
            value = truth(value >= rhs);
            break;
        case TK_OP_AND:
            value = truth(value != kFalse && rhs != kFalse);
            break;
        case TK_OP_OR:
            value = truth(value != kFalse || rhs != kFalse);
            break;
        default:
            break;
        }
    }
    outValue = value;
    return ShaderStatus::Ok;
}

ShaderStatus ShaderExpression::Evaluate(std::string_view expression, std::int64_t &outValue) {
    m_Expression = expression;
    m_Offset = 0;
    m_ErrorText.clear();
    ShaderStatus status = Advance();
    if (status == ShaderStatus::Ok) {
        status = ParseExpression(kPriorityWhole, outValue);
    }
    if (status == ShaderStatus::Ok && m_Token.type != TK_EOF) {
        SetError("Unexpected token after the condition.");
        status = ShaderStatus::ParseError;
    }
    return status;
}

} // namespace Runic::Renderer::Detail
