/**************************************************************************/
/*  expression.cpp                                                        */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/math/expression.cpp, core/variant/variant.cpp (booleanize), core/variant/variant_op.cpp; rewritten in Runic types.
#include "Shaders/Expression.hpp"

#include <cmath>
#include <format>
#include <limits>

namespace Runic::Renderer::Detail {

namespace {

// Godot's int64 arithmetic wraps on the machines it runs on (its C++ leaves the overflow undefined): here it wraps
// through unsigned arithmetic, which C++ defines.
std::int64_t WrappingAdd(std::int64_t a, std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) + static_cast<std::uint64_t>(b));
}
std::int64_t WrappingSubtract(std::int64_t a, std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) - static_cast<std::uint64_t>(b));
}
std::int64_t WrappingMultiply(std::int64_t a, std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) * static_cast<std::uint64_t>(b));
}
std::int64_t WrappingNegate(std::int64_t a) { return static_cast<std::int64_t>(-static_cast<std::uint64_t>(a)); }

// A shift by 64 or more is undefined in Godot's C++; the x86-64 and ARM64 shift instructions Godot runs on take the
// count modulo 64, which is what Godot does there ((1 << 64) == 1 holds in Godot 4.8's own evaluation).
constexpr std::int64_t kShiftCountMask = 63;

// Godot's Math::division_no_overflow and modulo_no_overflow (core/math/math_funcs.h).
constexpr std::int64_t kMinusOne = -1;
std::int64_t DivisionNoOverflow(std::int64_t num, std::int64_t den) {
    if (den == kMinusOne) {
        return WrappingNegate(num);
    }
    return num / den;
}
std::int64_t ModuloNoOverflow(std::int64_t num, std::int64_t den) {
    if (den == kMinusOne) {
        return 0;
    }
    return num % den;
}

// Godot's int64_t(double): a value outside int64's range, or NaN, is undefined in Godot's C++; x86-64's conversion
// gives the smallest value then, as here.
constexpr double kInt64Bound = 9223372036854775808.0; // 2^63
std::int64_t DoubleToInt(double value) {
    if (!(value >= -kInt64Bound && value < kInt64Bound)) {
        return std::numeric_limits<std::int64_t>::min();
    }
    return static_cast<std::int64_t>(value);
}

// The texts Godot's evaluators write into the result with their error (core/variant/variant_op.h).
constexpr std::string_view kDivisionByZero = "Division by zero error";
constexpr std::string_view kModuloByZero = "Modulo by zero error";
constexpr std::string_view kInvalidShift = "Invalid operands for bit shifting. Only positive operands are supported.";

// Godot's _op_names.
constexpr std::array<const char *, ExpressionValue::OP_MAX> kOpNames = {
    "==", "!=", "<",  "<=", ">", ">=", "+", "-",   "*",  "/",   "unary-", "unary+", "%",
    "**", "<<", ">>", "&",  "|", "^",  "~", "and", "or", "xor", "not",    "in",
};

// Godot's Variant::booleanize of a nil, a boolean or an integer, as the logic evaluators read their operands.
bool Truth(const ExpressionValue &value) { return value.Booleanize(); }

} // namespace

ShaderValue::Type ExpressionValue::GetType() const {
    switch (m_Value.index()) {
    case 1:
        return ShaderValue::BOOL;
    case 2:
        return ShaderValue::INT;
    case 3:
        return ShaderValue::STRING;
    default:
        return ShaderValue::NIL;
    }
}

bool ExpressionValue::Booleanize() const {
    switch (GetType()) {
    case ShaderValue::BOOL:
        return GetBool();
    case ShaderValue::INT:
        return GetInt() != 0;
    case ShaderValue::STRING:
        return !GetString().empty();
    default:
        return false;
    }
}

std::string ExpressionValue::GetOperatorName(Operator op) {
    RUNIC_SHADER_FAIL_INDEX_V(op, OP_MAX, "");
    return kOpNames[op];
}

void ExpressionValue::Evaluate(Operator op, const ExpressionValue &a, const ExpressionValue &b, ExpressionValue &outRet,
                               bool &outValid) {
    RUNIC_SHADER_FAIL_INDEX(op, OP_MAX);
    const ShaderValue::Type typeA = a.GetType();
    const ShaderValue::Type typeB = b.GetType();
    outRet = ExpressionValue();
    outValid = false;
    // Godot's rows for texts (comparison, concatenation, formatting, containment) are left out (D153): a text is never
    // an operand here, since the constants are integers and booleans and an evaluator's error text ends the execution
    // it is written in.
    RUNIC_SHADER_FAIL_COND(typeA == ShaderValue::STRING || typeB == ShaderValue::STRING);

    const bool nilA = typeA == ShaderValue::NIL;
    const bool nilB = typeB == ShaderValue::NIL;
    const bool intA = typeA == ShaderValue::INT;
    const bool intB = typeB == ShaderValue::INT;
    const bool boolA = typeA == ShaderValue::BOOL;
    const bool boolB = typeB == ShaderValue::BOOL;
    const bool ints = intA && intB;
    const bool bools = boolA && boolB;

    outValid = true;
    switch (op) {
    case OP_EQUAL:
        if (nilA && nilB) {
            outRet = ExpressionValue(true); // OperatorEvaluatorAlwaysTrue
            return;
        }
        if (nilA != nilB) {
            outRet = ExpressionValue(false); // OperatorEvaluatorAlwaysFalse, a nil against a bool or an int
            return;
        }
        if (ints) {
            outRet = ExpressionValue(a.GetInt() == b.GetInt());
            return;
        }
        if (bools) {
            outRet = ExpressionValue(a.GetBool() == b.GetBool());
            return;
        }
        break;
    case OP_NOT_EQUAL:
        if (nilA && nilB) {
            outRet = ExpressionValue(false); // OperatorEvaluatorAlwaysFalse
            return;
        }
        if (nilA != nilB) {
            outRet = ExpressionValue(true); // OperatorEvaluatorAlwaysTrue
            return;
        }
        if (ints) {
            outRet = ExpressionValue(a.GetInt() != b.GetInt());
            return;
        }
        if (bools) {
            outRet = ExpressionValue(a.GetBool() != b.GetBool());
            return;
        }
        break;
    case OP_LESS:
    case OP_LESS_EQUAL:
    case OP_GREATER:
    case OP_GREATER_EQUAL: {
        if (!ints && !bools) {
            break;
        }
        // A bool compares as false < true, as C++ compares Godot's bools.
        const std::int64_t left = ints ? a.GetInt() : static_cast<std::int64_t>(a.GetBool());
        const std::int64_t right = ints ? b.GetInt() : static_cast<std::int64_t>(b.GetBool());
        const bool result = op == OP_LESS         ? left < right
                            : op == OP_LESS_EQUAL ? left <= right
                            : op == OP_GREATER    ? left > right
                                                  : left >= right;
        outRet = ExpressionValue(result);
        return;
    }
    case OP_ADD:
        if (ints) {
            outRet = ExpressionValue(WrappingAdd(a.GetInt(), b.GetInt()));
            return;
        }
        break;
    case OP_SUBTRACT:
        if (ints) {
            outRet = ExpressionValue(WrappingSubtract(a.GetInt(), b.GetInt()));
            return;
        }
        break;
    case OP_MULTIPLY:
        if (ints) {
            outRet = ExpressionValue(WrappingMultiply(a.GetInt(), b.GetInt()));
            return;
        }
        break;
    case OP_DIVIDE: // OperatorEvaluatorDivNZ<int64_t, int64_t, int64_t>
        if (ints) {
            if (b.GetInt() == 0) {
                outValid = false;
                outRet = ExpressionValue(std::string(kDivisionByZero));
                return;
            }
            outRet = ExpressionValue(DivisionNoOverflow(a.GetInt(), b.GetInt()));
            return;
        }
        break;
    case OP_MODULE: // OperatorEvaluatorModNZ<int64_t, int64_t, int64_t>
        if (ints) {
            if (b.GetInt() == 0) {
                outValid = false;
                outRet = ExpressionValue(std::string(kModuloByZero));
                return;
            }
            outRet = ExpressionValue(ModuloNoOverflow(a.GetInt(), b.GetInt()));
            return;
        }
        break;
    case OP_POWER: // OperatorEvaluatorPow<int64_t, int64_t, int64_t>
        if (ints) {
            outRet = ExpressionValue(
                DoubleToInt(std::pow(static_cast<double>(a.GetInt()), static_cast<double>(b.GetInt()))));
            return;
        }
        break;
    case OP_NEGATE:
        if (intA && nilB) {
            outRet = ExpressionValue(WrappingNegate(a.GetInt()));
            return;
        }
        break;
    case OP_POSITIVE:
        if (intA && nilB) {
            outRet = ExpressionValue(a.GetInt());
            return;
        }
        break;
    case OP_SHIFT_LEFT:
    case OP_SHIFT_RIGHT: // OperatorEvaluatorShiftLeft and ShiftRight, their DEBUG_ENABLED check included
        if (ints) {
            const std::int64_t value = a.GetInt();
            const std::int64_t count = b.GetInt();
            if (count < 0 || value < 0) {
                outRet = ExpressionValue(std::string(kInvalidShift));
                outValid = false;
                return;
            }
            const std::int64_t masked = count & kShiftCountMask;
            outRet = ExpressionValue(op == OP_SHIFT_LEFT
                                         ? static_cast<std::int64_t>(static_cast<std::uint64_t>(value) << masked)
                                         : value >> masked);
            return;
        }
        break;
    case OP_BIT_AND:
        if (ints) {
            outRet = ExpressionValue(a.GetInt() & b.GetInt());
            return;
        }
        break;
    case OP_BIT_OR:
        if (ints) {
            outRet = ExpressionValue(a.GetInt() | b.GetInt());
            return;
        }
        break;
    case OP_BIT_XOR:
        if (ints) {
            outRet = ExpressionValue(a.GetInt() ^ b.GetInt());
            return;
        }
        break;
    case OP_BIT_NEGATE:
        if (intA && nilB) {
            outRet = ExpressionValue(~a.GetInt());
            return;
        }
        break;
    case OP_AND: // a nil, a bool or an int on either side, by its truth; two nils are not a row
        if (nilA && nilB) {
            break;
        }
        outRet = ExpressionValue(Truth(a) && Truth(b));
        return;
    case OP_OR: // the same rows, and two nils are always false
        outRet = ExpressionValue(Truth(a) || Truth(b));
        return;
    case OP_XOR: // the same rows as OP_AND
        if (nilA && nilB) {
            break;
        }
        outRet = ExpressionValue(Truth(a) != Truth(b));
        return;
    case OP_NOT: // OperatorEvaluatorAlwaysTrue for nil, NotBool, NotInt; the second operand is nil
        if (nilB) {
            outRet = ExpressionValue(!Truth(a));
            return;
        }
        break;
    case OP_IN: // containment needs a container on the right, which no expression value is
    case OP_MAX:
        break;
    }

    // Godot's Variant::evaluate when the table has no row for the pair.
    outValid = false;
    outRet = ExpressionValue();
}

const std::array<const char *, Expression::TK_MAX> Expression::kTokenName = {
    "CURLY BRACKET OPEN",
    "CURLY BRACKET CLOSE",
    "BRACKET OPEN",
    "BRACKET CLOSE",
    "PARENTHESIS OPEN",
    "PARENTHESIS CLOSE",
    "IDENTIFIER",
    "BUILTIN FUNC",
    "SELF",
    "CONSTANT",
    "BASIC TYPE",
    "COLON",
    "COMMA",
    "PERIOD",
    "OP IN",
    "OP EQUAL",
    "OP NOT EQUAL",
    "OP LESS",
    "OP LESS EQUAL",
    "OP GREATER",
    "OP GREATER EQUAL",
    "OP AND",
    "OP OR",
    "OP NOT",
    "OP ADD",
    "OP SUB",
    "OP MUL",
    "OP DIV",
    "OP MOD",
    "OP POW",
    "OP SHIFT LEFT",
    "OP SHIFT RIGHT",
    "OP BIT AND",
    "OP BIT OR",
    "OP BIT XOR",
    "OP BIT INVERT",
    "OP INPUT",
    "EOF",
    "ERROR",
};

Expression::ENode *Expression::ParseExpression() {
    std::vector<ExpressionNode> expressionNodes;

    while (true) {
        // keep appending stuff to expression
        ENode *expr = nullptr;

        Token tk;
        GetToken(tk);
        if (m_ErrorSet) {
            return nullptr;
        }

        // Godot's dictionaries ('{'), arrays ('['), inputs ('$'), `self`, constructors and built-in function calls
        // come here, on tokens ShaderExpression never makes (D153).
        switch (tk.type) {
        case TK_PARENTHESIS_OPEN: {
            // a subexpression
            ENode *e = ParseExpression();
            if (m_ErrorSet) {
                return nullptr;
            }
            GetToken(tk);
            if (tk.type != TK_PARENTHESIS_CLOSE) {
                SetError("Expected ')'");
                return nullptr;
            }

            expr = e;

        } break;
        case TK_IDENTIFIER: {
            const std::string identifier = tk.value.GetString();

            const int cofs = m_StrOfs;
            GetToken(tk);
            if (tk.type == TK_PARENTHESIS_OPEN) {
                // function call
                CallNode *funcCall = AllocNode<CallNode>();
                funcCall->method = identifier;
                SelfNode *selfNode = AllocNode<SelfNode>();
                funcCall->base = selfNode;

                while (true) {
                    int cofs2 = m_StrOfs;
                    GetToken(tk);
                    if (tk.type == TK_PARENTHESIS_CLOSE) {
                        break;
                    }
                    m_StrOfs = cofs2; // revert
                    // parse an expression
                    ENode *subexpr = ParseExpression();
                    if (!subexpr) {
                        return nullptr;
                    }

                    funcCall->arguments.push_back(subexpr);

                    cofs2 = m_StrOfs;
                    GetToken(tk);
                    if (tk.type == TK_COMMA) {
                        // all good
                    } else if (tk.type == TK_PARENTHESIS_CLOSE) {
                        m_StrOfs = cofs2;
                    } else {
                        SetError("Expected ',' or ')'");
                    }
                }

                expr = funcCall;
            } else {
                // named indexing
                m_StrOfs = cofs;

                int inputIndex = -1;
                for (int i = 0; i < std::ssize(m_InputNames); i++) {
                    if (m_InputNames[i] == identifier) {
                        inputIndex = i;
                        break;
                    }
                }

                if (inputIndex != -1) {
                    InputNode *input = AllocNode<InputNode>();
                    input->index = inputIndex;
                    expr = input;
                } else {
                    NamedIndexNode *index = AllocNode<NamedIndexNode>();
                    SelfNode *selfNode = AllocNode<SelfNode>();
                    index->base = selfNode;
                    index->name = identifier;
                    expr = index;
                }
            }
        } break;
        case TK_CONSTANT: {
            ConstantNode *constant = AllocNode<ConstantNode>();
            constant->value = tk.value;
            expr = constant;
        } break;
        case TK_OP_SUB: {
            ExpressionNode e;
            e.isOp = true;
            e.op = ExpressionValue::OP_NEGATE;
            expressionNodes.push_back(e);
            continue;
        }
        case TK_OP_NOT: {
            ExpressionNode e;
            e.isOp = true;
            e.op = ExpressionValue::OP_NOT;
            expressionNodes.push_back(e);
            continue;
        }

        default: {
            SetError("Expected expression.");
            return nullptr;
        }
        }

        // before going to operators, must check indexing! Godot reads the next token for a value index ('[') or a
        // named index or call ('.'), which ShaderExpression never makes (D153), and gives it back.
        {
            const int cofs2 = m_StrOfs;
            GetToken(tk);
            if (m_ErrorSet) {
                return nullptr;
            }
            m_StrOfs = cofs2;
        }

        // push expression
        {
            ExpressionNode e;
            e.isOp = false;
            e.node = expr;
            expressionNodes.push_back(e);
        }

        // ok finally look for an operator

        const int cofs = m_StrOfs;
        GetToken(tk);
        if (m_ErrorSet) {
            return nullptr;
        }

        ExpressionValue::Operator op = ExpressionValue::OP_MAX;

        switch (tk.type) {
        case TK_OP_IN:
            op = ExpressionValue::OP_IN;
            break;
        case TK_OP_EQUAL:
            op = ExpressionValue::OP_EQUAL;
            break;
        case TK_OP_NOT_EQUAL:
            op = ExpressionValue::OP_NOT_EQUAL;
            break;
        case TK_OP_LESS:
            op = ExpressionValue::OP_LESS;
            break;
        case TK_OP_LESS_EQUAL:
            op = ExpressionValue::OP_LESS_EQUAL;
            break;
        case TK_OP_GREATER:
            op = ExpressionValue::OP_GREATER;
            break;
        case TK_OP_GREATER_EQUAL:
            op = ExpressionValue::OP_GREATER_EQUAL;
            break;
        case TK_OP_AND:
            op = ExpressionValue::OP_AND;
            break;
        case TK_OP_OR:
            op = ExpressionValue::OP_OR;
            break;
        case TK_OP_NOT:
            op = ExpressionValue::OP_NOT;
            break;
        case TK_OP_ADD:
            op = ExpressionValue::OP_ADD;
            break;
        case TK_OP_SUB:
            op = ExpressionValue::OP_SUBTRACT;
            break;
        case TK_OP_MUL:
            op = ExpressionValue::OP_MULTIPLY;
            break;
        case TK_OP_DIV:
            op = ExpressionValue::OP_DIVIDE;
            break;
        case TK_OP_MOD:
            op = ExpressionValue::OP_MODULE;
            break;
        case TK_OP_POW:
            op = ExpressionValue::OP_POWER;
            break;
        case TK_OP_SHIFT_LEFT:
            op = ExpressionValue::OP_SHIFT_LEFT;
            break;
        case TK_OP_SHIFT_RIGHT:
            op = ExpressionValue::OP_SHIFT_RIGHT;
            break;
        case TK_OP_BIT_AND:
            op = ExpressionValue::OP_BIT_AND;
            break;
        case TK_OP_BIT_OR:
            op = ExpressionValue::OP_BIT_OR;
            break;
        case TK_OP_BIT_XOR:
            op = ExpressionValue::OP_BIT_XOR;
            break;
        case TK_OP_BIT_INVERT:
            op = ExpressionValue::OP_BIT_NEGATE;
            break;
        default: {
        }
        }

        if (op == ExpressionValue::OP_MAX) { // stop appending stuff
            m_StrOfs = cofs;
            break;
        }

        // push operator and go on
        {
            ExpressionNode e;
            e.isOp = true;
            e.op = op;
            expressionNodes.push_back(e);
        }
    }

    /* Reduce the set of expressions and place them in an operator tree, respecting precedence */

    while (expressionNodes.size() > 1) {
        int nextOp = -1;
        int minPriority = 0xFFFFF;
        bool isUnary = false;

        for (int i = 0; i < std::ssize(expressionNodes); i++) {
            if (!expressionNodes[i].isOp) {
                continue;
            }

            int priority = 0;

            bool unary = false;

            switch (expressionNodes[i].op) {
            case ExpressionValue::OP_POWER:
                priority = 0;
                break;
            case ExpressionValue::OP_BIT_NEGATE:
                priority = 1;
                unary = true;
                break;
            case ExpressionValue::OP_NEGATE:
                priority = 2;
                unary = true;
                break;
            case ExpressionValue::OP_MULTIPLY:
            case ExpressionValue::OP_DIVIDE:
            case ExpressionValue::OP_MODULE:
                priority = 3;
                break;
            case ExpressionValue::OP_ADD:
            case ExpressionValue::OP_SUBTRACT:
                priority = 4;
                break;
            case ExpressionValue::OP_SHIFT_LEFT:
            case ExpressionValue::OP_SHIFT_RIGHT:
                priority = 5;
                break;
            case ExpressionValue::OP_BIT_AND:
                priority = 6;
                break;
            case ExpressionValue::OP_BIT_XOR:
                priority = 7;
                break;
            case ExpressionValue::OP_BIT_OR:
                priority = 8;
                break;
            case ExpressionValue::OP_LESS:
            case ExpressionValue::OP_LESS_EQUAL:
            case ExpressionValue::OP_GREATER:
            case ExpressionValue::OP_GREATER_EQUAL:
            case ExpressionValue::OP_EQUAL:
            case ExpressionValue::OP_NOT_EQUAL:
                priority = 9;
                break;
            case ExpressionValue::OP_IN:
                priority = 11;
                break;
            case ExpressionValue::OP_NOT:
                priority = 12;
                unary = true;
                break;
            case ExpressionValue::OP_AND:
                priority = 13;
                break;
            case ExpressionValue::OP_OR:
                priority = 14;
                break;
            default: {
                SetError("Parser bug, invalid operator in expression: " +
                         std::to_string(static_cast<int>(expressionNodes[i].op)));
                return nullptr;
            }
            }

            if (priority < minPriority) {
                // < is used for left to right (default)
                // <= is used for right to left

                nextOp = i;
                minPriority = priority;
                isUnary = unary;
            }
        }

        if (nextOp == -1) {
            SetError("Yet another parser bug....");
            RUNIC_SHADER_FAIL_V(nullptr);
        }

        // OK! create operator..
        if (isUnary) {
            int exprPos = nextOp;
            while (expressionNodes[exprPos].isOp) {
                exprPos++;
                if (exprPos == std::ssize(expressionNodes)) {
                    // can happen..
                    SetError("Unexpected end of expression...");
                    return nullptr;
                }
            }

            // consecutively do unary operators
            for (int i = exprPos - 1; i >= nextOp; i--) {
                OperatorNode *op = AllocNode<OperatorNode>();
                op->op = expressionNodes[i].op;
                op->nodes[0] = expressionNodes[i + 1].node;
                op->nodes[1] = nullptr;
                expressionNodes[i].isOp = false;
                expressionNodes[i].node = op;
                expressionNodes.erase(expressionNodes.begin() + i + 1);
            }

        } else {
            if (nextOp < 1 || nextOp >= (std::ssize(expressionNodes) - 1)) {
                SetError("Parser bug...");
                RUNIC_SHADER_FAIL_V(nullptr);
            }

            OperatorNode *op = AllocNode<OperatorNode>();
            op->op = expressionNodes[nextOp].op;

            if (expressionNodes[nextOp - 1].isOp) {
                SetError("Parser bug...");
                RUNIC_SHADER_FAIL_V(nullptr);
            }

            if (expressionNodes[nextOp + 1].isOp) {
                // this is not invalid and can really appear
                // but it becomes invalid anyway because no binary op
                // can be followed by a unary op in a valid combination,
                // due to how precedence works, unaries will always disappear first

                SetError("Unexpected two consecutive operators.");
                return nullptr;
            }

            op->nodes[0] = expressionNodes[nextOp - 1].node; // expression goes as left
            op->nodes[1] = expressionNodes[nextOp + 1].node; // next expression goes as right

            // replace all 3 nodes by this operator and make it an expression
            expressionNodes[nextOp - 1].node = op;
            expressionNodes.erase(expressionNodes.begin() + nextOp);
            expressionNodes.erase(expressionNodes.begin() + nextOp);
        }
    }

    return expressionNodes[0].node;
}

bool Expression::CompileExpression() {
    if (!m_ExpressionDirty) {
        return m_ErrorSet;
    }

    m_Nodes.clear();
    m_Root = nullptr;

    m_ErrorStr.clear();
    m_ErrorSet = false;
    m_StrOfs = 0;

    m_Root = ParseExpression();

    if (m_ErrorSet) {
        m_Root = nullptr;
        m_Nodes.clear();
        return true;
    }

    m_ExpressionDirty = false;
    return false;
}

bool Expression::ExecuteNode(std::span<const ExpressionValue> inputs, const ENode *node, ExpressionValue &outRet,
                             bool constCallsOnly, std::string &outErrorStr) {
    switch (node->type) {
    case ENode::TYPE_INPUT: {
        const auto *in = static_cast<const InputNode *>(node);
        if (in->index < 0 || in->index >= std::ssize(inputs)) {
            outErrorStr = std::format("Invalid input {} (not passed) in expression", in->index);
            return true;
        }
        outRet = inputs[in->index];
    } break;
    case ENode::TYPE_CONSTANT: {
        const auto *c = static_cast<const ConstantNode *>(node);
        outRet = c->value;

    } break;
    case ENode::TYPE_SELF: {
        // Godot's p_instance, an Object, which the Engine does not have: it is never passed.
        outErrorStr = "self can't be used because instance is null (not passed)";
        return true;
    }
    case ENode::TYPE_OPERATOR: {
        const auto *op = static_cast<const OperatorNode *>(node);

        ExpressionValue a;
        bool ret = ExecuteNode(inputs, op->nodes[0], a, constCallsOnly, outErrorStr);
        if (ret) {
            return true;
        }

        ExpressionValue b;

        if (op->nodes[1]) {
            ret = ExecuteNode(inputs, op->nodes[1], b, constCallsOnly, outErrorStr);
            if (ret) {
                return true;
            }
        }

        bool valid = true;
        ExpressionValue::Evaluate(op->op, a, b, outRet, valid);
        if (!valid) {
            outErrorStr =
                std::format("Invalid operands to operator {}, {} and {}.", ExpressionValue::GetOperatorName(op->op),
                            ShaderValue::GetTypeName(a.GetType()), ShaderValue::GetTypeName(b.GetType()));
            return true;
        }

    } break;
    case ENode::TYPE_NAMED_INDEX: {
        const auto *index = static_cast<const NamedIndexNode *>(node);

        ExpressionValue base;
        const bool ret = ExecuteNode(inputs, index->base, base, constCallsOnly, outErrorStr);
        if (ret) {
            return true;
        }

        // Godot's base.get_named: an integer or a boolean has no named member (an Object's are not reached here), so
        // the value is nil.
        outRet = ExpressionValue();
        outErrorStr = std::format("Invalid named index '{}' for base type {}", index->name,
                                  ShaderValue::GetTypeName(base.GetType()));
        return true;
    }
    case ENode::TYPE_CALL: {
        const auto *call = static_cast<const CallNode *>(node);

        ExpressionValue base;
        bool ret = ExecuteNode(inputs, call->base, base, constCallsOnly, outErrorStr);

        if (ret) {
            return true;
        }

        std::vector<ExpressionValue> arr(call->arguments.size());
        for (int i = 0; i < std::ssize(call->arguments); i++) {
            ExpressionValue value;
            ret = ExecuteNode(inputs, call->arguments[i], value, constCallsOnly, outErrorStr);

            if (ret) {
                return true;
            }
            arr[i] = value;
        }

        // Godot's base.callp (or call_const): an integer or a boolean has no method to call (an Object's are not
        // reached here).
        outErrorStr = std::format("On call to '{}':", call->method);
        return true;
    }
    case ENode::TYPE_INDEX:
    case ENode::TYPE_ARRAY:
    case ENode::TYPE_DICTIONARY:
    case ENode::TYPE_CONSTRUCTOR:
    case ENode::TYPE_BUILTIN_FUNC:
        // No such node is made here (D153).
        RUNIC_SHADER_FAIL_V(true);
    }
    return false;
}

ShaderStatus Expression::Parse(std::string_view expression, const std::vector<std::string> &inputNames) {
    m_Nodes.clear();
    m_Root = nullptr;

    m_ErrorStr.clear();
    m_ErrorSet = false;
    m_StrOfs = 0;
    m_InputNames = inputNames;

    m_Expression = expression;
    m_Root = ParseExpression();

    if (m_ErrorSet) {
        m_Root = nullptr;
        m_Nodes.clear();
        return ShaderStatus::InvalidParameter;
    }

    return ShaderStatus::Ok;
}

ExpressionValue Expression::Execute(std::span<const ExpressionValue> inputs, bool showError, bool constCallsOnly) {
    if (m_ErrorSet) {
        RUNIC_SHADER_FAIL_V_MSG(ExpressionValue(), std::format("There was previously a parse error: {}.", m_ErrorStr));
    }

    m_ExecutionError = false;
    ExpressionValue output;
    std::string errorTxt;
    const bool err = ExecuteNode(inputs, m_Root, output, constCallsOnly, errorTxt);
    if (err) {
        m_ExecutionError = true;
        m_ErrorStr = errorTxt;
        if (showError) {
            RUNIC_SHADER_FAIL_V_MSG(ExpressionValue(), m_ErrorStr);
        }
    }

    return output;
}

bool Expression::HasExecuteFailed() const { return m_ExecutionError; }

std::string Expression::GetErrorText() const { return m_ErrorStr; }

} // namespace Runic::Renderer::Detail
