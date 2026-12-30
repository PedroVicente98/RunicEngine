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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/shader_expression.cpp; rewritten in Runic types.
#include "Shaders/ShaderExpression.hpp"

#include "Shaders/ShaderStrings.hpp"

namespace Runic::Renderer::Detail {

namespace {

// Godot's GET_CHAR at the end of the text.
constexpr char kEndOfText = '\0';
// The last byte Godot's tokenizer skips as a space.
constexpr unsigned char kLastSpace = ' ';

// Godot's states of a number being read.
enum NumberReading : std::uint8_t {
    READING_SIGN,
    READING_INT,
    READING_HEX,
    READING_BIN,
    READING_DEC,
    READING_EXP,
    READING_DONE,
};

bool IsBinaryDigit(char c) { return c == '0' || c == '1'; }
// Godot's is_unicode_identifier_start and is_unicode_identifier_continue, on ASCII (D154).
bool IsIdentifierStart(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool IsIdentifierContinue(char c) { return IsIdentifierStart(c) || IsDigit(c); }

} // namespace

ShaderStatus ShaderExpression::GetToken(Token &outToken) {
    const auto getChar = [this]() {
        return m_StrOfs >= std::ssize(m_Expression) ? kEndOfText : m_Expression[m_StrOfs++];
    };
    // Godot's expression[str_ofs], whose end reads as the String's null.
    const auto charAt = [this](int offset) {
        return offset >= std::ssize(m_Expression) ? kEndOfText : m_Expression[offset];
    };
    while (true) {
        char cchar = getChar();
        bool invalidCharacter = false;

        switch (cchar) {
        case kEndOfText: {
            outToken.type = TK_EOF;
            return ShaderStatus::Ok;
        }
        case '{': {
            invalidCharacter = true;
            break;
        }
        case '}': {
            invalidCharacter = true;
            break;
        }
        case '[': {
            invalidCharacter = true;
            break;
        }
        case ']': {
            invalidCharacter = true;
            break;
        }
        case '(': {
            outToken.type = TK_PARENTHESIS_OPEN;
            return ShaderStatus::Ok;
        }
        case ')': {
            outToken.type = TK_PARENTHESIS_CLOSE;
            return ShaderStatus::Ok;
        }
        case ',': {
            invalidCharacter = true;
            break;
        }
        case ':': {
            invalidCharacter = true;
            break;
        }
        case '$': {
            invalidCharacter = true;
            break;
        }
        case '=': {
            cchar = getChar();
            if (cchar == '=') {
                outToken.type = TK_OP_EQUAL;
            } else {
                SetError("Expected '='.");
                outToken.type = TK_ERROR;
                return ShaderStatus::ParseError;
            }
            return ShaderStatus::Ok;
        }
        case '!': {
            if (charAt(m_StrOfs) == '=') {
                outToken.type = TK_OP_NOT_EQUAL;
                m_StrOfs++;
            } else {
                outToken.type = TK_OP_NOT;
            }
            return ShaderStatus::Ok;
        }
        case '>': {
            if (charAt(m_StrOfs) == '=') {
                outToken.type = TK_OP_GREATER_EQUAL;
                m_StrOfs++;
            } else if (charAt(m_StrOfs) == '>') {
                outToken.type = TK_OP_SHIFT_RIGHT;
                m_StrOfs++;
            } else {
                outToken.type = TK_OP_GREATER;
            }
            return ShaderStatus::Ok;
        }
        case '<': {
            if (charAt(m_StrOfs) == '=') {
                outToken.type = TK_OP_LESS_EQUAL;
                m_StrOfs++;
            } else if (charAt(m_StrOfs) == '<') {
                outToken.type = TK_OP_SHIFT_LEFT;
                m_StrOfs++;
            } else {
                outToken.type = TK_OP_LESS;
            }
            return ShaderStatus::Ok;
        }
        case '+': {
            outToken.type = TK_OP_ADD;
            return ShaderStatus::Ok;
        }
        case '-': {
            outToken.type = TK_OP_SUB;
            return ShaderStatus::Ok;
        }
        case '/': {
            outToken.type = TK_OP_DIV;
            return ShaderStatus::Ok;
        }
        case '*': {
            outToken.type = TK_OP_MUL;
            return ShaderStatus::Ok;
        }
        case '%': {
            outToken.type = TK_OP_MOD;
            return ShaderStatus::Ok;
        }
        case '&': {
            if (charAt(m_StrOfs) == '&') {
                outToken.type = TK_OP_AND;
                m_StrOfs++;
            } else {
                outToken.type = TK_OP_BIT_AND;
            }
            return ShaderStatus::Ok;
        }
        case '|': {
            if (charAt(m_StrOfs) == '|') {
                outToken.type = TK_OP_OR;
                m_StrOfs++;
            } else {
                outToken.type = TK_OP_BIT_OR;
            }
            return ShaderStatus::Ok;
        }
        // Godot's bug (P96): it breaks out of the switch here instead of returning, so the loop reads the next token
        // over this one and the operator is lost.
        case '^': {
            outToken.type = TK_OP_BIT_XOR;
            break;
        }
        case '~': {
            outToken.type = TK_OP_BIT_INVERT;
            break;
        }
        case '\'': {
            invalidCharacter = true;
            break;
        }
        case '"': {
            invalidCharacter = true;
            break;
        }
        default: {
            if (static_cast<unsigned char>(cchar) <= kLastSpace) {
                break;
            }

            const char nextChar = charAt(m_StrOfs);
            if (IsDigit(cchar)) {
                // a number

                std::string num;
                NumberReading reading = READING_INT;

                char c = cchar;
                bool expSign = false;
                bool expBeg = false;
                bool binBeg = false;
                bool hexBeg = false;
                bool isFloat = false;
                bool isFirstChar = true;

                while (true) {
                    switch (reading) {
                    case READING_INT: {
                        if (IsDigit(c)) {
                            if (isFirstChar && c == '0') {
                                if (nextChar == 'b' || nextChar == 'B') {
                                    reading = READING_BIN;
                                } else if (nextChar == 'x' || nextChar == 'X') {
                                    reading = READING_HEX;
                                }
                            }
                        } else if (c == '.') {
                            reading = READING_DEC;
                            isFloat = true;
                        } else if (c == 'e' || c == 'E') {
                            reading = READING_EXP;
                            isFloat = true;
                        } else {
                            reading = READING_DONE;
                        }
                        if (isFloat) {
                            SetError("Floating-point number operations are not supported by the shader preprocessor.");
                            outToken.type = TK_ERROR;
                            return ShaderStatus::ParseError;
                        }
                    } break;
                    case READING_BIN: {
                        if (binBeg && !IsBinaryDigit(c)) {
                            reading = READING_DONE;
                        } else if (c == 'b' || c == 'B') {
                            binBeg = true;
                        }

                    } break;
                    case READING_HEX: {
                        if (hexBeg && !IsHexDigit(c)) {
                            reading = READING_DONE;
                        } else if (c == 'x' || c == 'X') {
                            hexBeg = true;
                        }

                    } break;
                    case READING_DEC: {
                        if (IsDigit(c)) {
                        } else if (c == 'e' || c == 'E') {
                            reading = READING_EXP;
                        } else {
                            reading = READING_DONE;
                        }

                    } break;
                    case READING_EXP: {
                        if (IsDigit(c)) {
                            expBeg = true;

                        } else if ((c == '-' || c == '+') && !expSign && !expBeg) {
                            expSign = true;

                        } else {
                            reading = READING_DONE;
                        }
                    } break;
                    case READING_SIGN:
                    case READING_DONE:
                        break;
                    }

                    if (reading == READING_DONE) {
                        break;
                    }
                    num += c;
                    c = getChar();
                    isFirstChar = false;
                }

                if (c != kEndOfText) {
                    m_StrOfs--;
                }

                outToken.type = TK_CONSTANT;

                // A floating-point number has returned its error above, so Godot's to_float is never reached.
                if (binBeg) {
                    outToken.value = ExpressionValue(BinToInt(num));
                } else if (hexBeg) {
                    outToken.value = ExpressionValue(HexToInt(num));
                } else {
                    outToken.value = ExpressionValue(ToInt(num));
                }
                return ShaderStatus::Ok;

            } else if (IsIdentifierStart(cchar)) {
                std::string id(1, cchar);
                cchar = getChar();

                while (IsIdentifierContinue(cchar)) {
                    id += cchar;
                    cchar = getChar();
                }

                m_StrOfs--; // go back one

                if (id == "true") {
                    outToken.type = TK_CONSTANT;
                    outToken.value = ExpressionValue(true);
                } else if (id == "false") {
                    outToken.type = TK_CONSTANT;
                    outToken.value = ExpressionValue(false);
                } else {
                    outToken.type = TK_IDENTIFIER;
                    outToken.value = ExpressionValue(id);
                }

                return ShaderStatus::Ok;
            } else {
                invalidCharacter = true;
            }
        }
        }
        if (invalidCharacter) {
            SetError("Unexpected character.");
            outToken.type = TK_ERROR;
            return ShaderStatus::ParseError;
        }
    }
    outToken.type = TK_ERROR;
    return ShaderStatus::ParseError;
}

} // namespace Runic::Renderer::Detail
