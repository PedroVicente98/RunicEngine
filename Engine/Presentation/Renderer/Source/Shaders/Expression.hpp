/**************************************************************************/
/*  expression.h                                                          */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/expression.h, core/variant/variant.h (Operator), core/variant/variant_op.h; rewritten in Runic types.
#pragma once

// Godot's Expression, which Godot's shader preprocessor evaluates a #if or #elif condition with, through
// ShaderExpression (REN-6 checkpoint 1, step 7, part 3): the condition is parsed into Godot's tree of nodes, then
// executed with Godot's Variant operators. ShaderExpression replaces the tokenizer, and its tokens are constants
// (integers and booleans), parentheses, identifiers and operators. What only Expression's own tokenizer reaches serves
// the scripts' Expression class, which the Engine does not have, and is left out (D153): that tokenizer (strings, the
// built-in functions and types, `self`, `in`, `**`, `$` inputs) and the dictionaries, arrays, constructors, built-in
// function calls, member access and indexing its tokens make. Godot's base instance is an Object, which the Engine
// does not have either: `self`, and a named index or a call on it, fail as Godot's do when no instance is passed.
// Contract: ARCHITECTURE.md.

#include "ShaderValue.hpp"
#include "Shaders/ShaderCommon.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Runic::Renderer::Detail {

// Godot's Variant as an expression's value: what the conditions' constants and Godot's operators on them make (an
// integer, a boolean, or the text an evaluator writes into its result with its error), and an identifier's name in a
// token. The types are Godot's Variant::Type (ShaderValue's), with Godot's names.
class ExpressionValue {
  public:
    // Godot's Variant::Operator.
    enum Operator : std::uint8_t {
        // comparison
        OP_EQUAL,
        OP_NOT_EQUAL,
        OP_LESS,
        OP_LESS_EQUAL,
        OP_GREATER,
        OP_GREATER_EQUAL,
        // mathematic
        OP_ADD,
        OP_SUBTRACT,
        OP_MULTIPLY,
        OP_DIVIDE,
        OP_NEGATE,
        OP_POSITIVE,
        OP_MODULE,
        OP_POWER,
        // bitwise
        OP_SHIFT_LEFT,
        OP_SHIFT_RIGHT,
        OP_BIT_AND,
        OP_BIT_OR,
        OP_BIT_XOR,
        OP_BIT_NEGATE,
        // logic
        OP_AND,
        OP_OR,
        OP_XOR,
        OP_NOT,
        // containment
        OP_IN,
        OP_MAX
    };

    ExpressionValue() = default;
    explicit ExpressionValue(bool value) : m_Value(value) {}
    explicit ExpressionValue(std::int64_t value) : m_Value(value) {}
    explicit ExpressionValue(std::string value) : m_Value(std::move(value)) {}

    ShaderValue::Type GetType() const;
    bool GetBool() const { return std::get<bool>(m_Value); }
    std::int64_t GetInt() const { return std::get<std::int64_t>(m_Value); }
    const std::string &GetString() const { return std::get<std::string>(m_Value); }
    // Godot's Variant::booleanize: nil is false, a boolean itself, an integer true when not zero, a text when not
    // empty.
    bool Booleanize() const;

    static std::string GetOperatorName(Operator op);
    // Godot's Variant::evaluate over Godot's operator table, whose rows for nil, booleans and integers are here: the
    // operands are integers and booleans, and nil as a unary operator's second (a text only ever ends an execution).
    // An operator a pair has no row for leaves outRet nil and outValid false; an integer division or modulo by zero,
    // and a shift of a negative number or by one, write the error's text into outRet, as Godot's evaluators do.
    static void Evaluate(Operator op, const ExpressionValue &a, const ExpressionValue &b, ExpressionValue &outRet,
                         bool &outValid);

  private:
    std::variant<std::monostate, bool, std::int64_t, std::string> m_Value;
};

class Expression {
  public:
    Expression() = default;
    Expression(const Expression &) = delete;
    Expression &operator=(const Expression &) = delete;
    virtual ~Expression() = default;

    // Godot's parse: Ok, or InvalidParameter with the error's text in GetErrorText.
    ShaderStatus Parse(std::string_view expression, const std::vector<std::string> &inputNames = {});
    // Godot's execute, with no base instance: the value, which is nil, or an evaluator's error text, when the
    // execution failed (HasExecuteFailed, GetErrorText); showError logs the failure and returns nil, as Godot prints
    // it.
    ExpressionValue Execute(std::span<const ExpressionValue> inputs = {}, bool showError = true,
                            bool constCallsOnly = false);
    bool HasExecuteFailed() const;
    std::string GetErrorText() const;

  protected:
    std::string m_Expression;

    // Godot's str_ofs: where the tokenizer reads, a byte of the UTF-8 text here (a character in Godot's).
    int m_StrOfs = 0;
    bool m_ExpressionDirty = false;

    // Godot's _compile_expression, which Godot never calls.
    bool CompileExpression();

    enum TokenType : std::uint8_t {
        TK_CURLY_BRACKET_OPEN,
        TK_CURLY_BRACKET_CLOSE,
        TK_BRACKET_OPEN,
        TK_BRACKET_CLOSE,
        TK_PARENTHESIS_OPEN,
        TK_PARENTHESIS_CLOSE,
        TK_IDENTIFIER,
        TK_BUILTIN_FUNC,
        TK_SELF,
        TK_CONSTANT,
        TK_BASIC_TYPE,
        TK_COLON,
        TK_COMMA,
        TK_PERIOD,
        TK_OP_IN,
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
        TK_OP_POW,
        TK_OP_SHIFT_LEFT,
        TK_OP_SHIFT_RIGHT,
        TK_OP_BIT_AND,
        TK_OP_BIT_OR,
        TK_OP_BIT_XOR,
        TK_OP_BIT_INVERT,
        TK_INPUT,
        TK_EOF,
        TK_ERROR,
        TK_MAX
    };

    static const std::array<const char *, TK_MAX> kTokenName;
    struct Token {
        TokenType type = TK_EOF;
        ExpressionValue value;
    };

    void SetError(const std::string &error) {
        if (m_ErrorSet) {
            return;
        }
        m_ErrorStr = error;
        m_ErrorSet = true;
    }

    // Godot's _get_token. Expression's own, the scripts' tokenizer, is left out (D153): the derived class gives the
    // tokens.
    virtual ShaderStatus GetToken(Token &outToken) = 0;

    std::string m_ErrorStr;
    bool m_ErrorSet = true;

    struct ENode {
        // Godot's node types; no node of an index, array, dictionary, constructor or built-in function is made here
        // (D153).
        enum Type : std::uint8_t {
            TYPE_INPUT,
            TYPE_CONSTANT,
            TYPE_SELF,
            TYPE_OPERATOR,
            TYPE_INDEX,
            TYPE_NAMED_INDEX,
            TYPE_ARRAY,
            TYPE_DICTIONARY,
            TYPE_CONSTRUCTOR,
            TYPE_BUILTIN_FUNC,
            TYPE_CALL
        };

        Type type = TYPE_INPUT;

        ENode() = default;
        ENode(const ENode &) = delete;
        ENode &operator=(const ENode &) = delete;
        virtual ~ENode() = default;
    };

    // Godot's union of an operator and a node.
    struct ExpressionNode {
        bool isOp = false;
        ExpressionValue::Operator op = ExpressionValue::OP_MAX;
        ENode *node = nullptr;
    };

    ENode *ParseExpression();

    struct InputNode : public ENode {
        int index = 0;
        InputNode() { type = TYPE_INPUT; }
    };

    struct ConstantNode : public ENode {
        ExpressionValue value;
        ConstantNode() { type = TYPE_CONSTANT; }
    };

    struct OperatorNode : public ENode {
        ExpressionValue::Operator op = ExpressionValue::OP_ADD;

        std::array<ENode *, 2> nodes = {nullptr, nullptr};

        OperatorNode() { type = TYPE_OPERATOR; }
    };

    struct SelfNode : public ENode {
        SelfNode() { type = TYPE_SELF; }
    };

    struct NamedIndexNode : public ENode {
        ENode *base = nullptr;
        std::string name;

        NamedIndexNode() { type = TYPE_NAMED_INDEX; }
    };

    struct CallNode : public ENode {
        ENode *base = nullptr;
        std::string method;
        std::vector<ENode *> arguments;

        CallNode() { type = TYPE_CALL; }
    };

    // Godot's alloc_node: the expression owns its nodes, freed with the next parse or with it.
    template <typename T> T *AllocNode() {
        auto node = std::make_unique<T>();
        T *allocated = node.get();
        m_Nodes.push_back(std::move(node));
        return allocated;
    }

    ENode *m_Root = nullptr;
    std::vector<std::unique_ptr<ENode>> m_Nodes;

    std::vector<std::string> m_InputNames;

    bool m_ExecutionError = false;
    // Godot's _execute, with no instance: true when it failed, with the error's text in outErrorStr.
    bool ExecuteNode(std::span<const ExpressionValue> inputs, const ENode *node, ExpressionValue &outRet,
                     bool constCallsOnly, std::string &outErrorStr);
};

} // namespace Runic::Renderer::Detail
