#pragma once
/**************************************************************************/
/*  shader_language.h                                                     */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/shader_language.h; rewritten in Runic types.

#include "Shaders/PropertyInfo.hpp"
#include "Shaders/ShaderCommon.hpp"
#include "Shaders/ShaderWarnings.hpp"
#if RUNIC_DEVELOPMENT_BUILD
#include "Shaders/EditorLanguage.hpp"
#endif
#include <atomic>
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Runic::Renderer::Detail {

class ShaderLanguage {
  public:
    struct TkPos {
        int charIdx;
        int tkLine;
    };

    enum TokenType {
        TK_EMPTY,
        TK_IDENTIFIER,
        TK_TRUE,
        TK_FALSE,
        TK_FLOAT_CONSTANT,
        TK_INT_CONSTANT,
        TK_UINT_CONSTANT,
        TK_STRING_CONSTANT,
        TK_TYPE_VOID,
        TK_TYPE_BOOL,
        TK_TYPE_BVEC2,
        TK_TYPE_BVEC3,
        TK_TYPE_BVEC4,
        TK_TYPE_INT,
        TK_TYPE_IVEC2,
        TK_TYPE_IVEC3,
        TK_TYPE_IVEC4,
        TK_TYPE_UINT,
        TK_TYPE_UVEC2,
        TK_TYPE_UVEC3,
        TK_TYPE_UVEC4,
        TK_TYPE_FLOAT,
        TK_TYPE_VEC2,
        TK_TYPE_VEC3,
        TK_TYPE_VEC4,
        TK_TYPE_MAT2,
        TK_TYPE_MAT3,
        TK_TYPE_MAT4,
        TK_TYPE_SAMPLER2D,
        TK_TYPE_ISAMPLER2D,
        TK_TYPE_USAMPLER2D,
        TK_TYPE_SAMPLER2DARRAY,
        TK_TYPE_ISAMPLER2DARRAY,
        TK_TYPE_USAMPLER2DARRAY,
        TK_TYPE_SAMPLER3D,
        TK_TYPE_ISAMPLER3D,
        TK_TYPE_USAMPLER3D,
        TK_TYPE_SAMPLERCUBE,
        TK_TYPE_SAMPLERCUBEARRAY,
        TK_TYPE_SAMPLEREXT,
        TK_INTERPOLATION_FLAT,
        TK_INTERPOLATION_SMOOTH,
        TK_CONST,
        TK_STRUCT,
        TK_PRECISION_LOW,
        TK_PRECISION_MID,
        TK_PRECISION_HIGH,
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
        TK_OP_ASSIGN,
        TK_OP_ASSIGN_ADD,
        TK_OP_ASSIGN_SUB,
        TK_OP_ASSIGN_MUL,
        TK_OP_ASSIGN_DIV,
        TK_OP_ASSIGN_MOD,
        TK_OP_ASSIGN_SHIFT_LEFT,
        TK_OP_ASSIGN_SHIFT_RIGHT,
        TK_OP_ASSIGN_BIT_AND,
        TK_OP_ASSIGN_BIT_OR,
        TK_OP_ASSIGN_BIT_XOR,
        TK_OP_BIT_AND,
        TK_OP_BIT_OR,
        TK_OP_BIT_XOR,
        TK_OP_BIT_INVERT,
        TK_OP_INCREMENT,
        TK_OP_DECREMENT,
        TK_CF_IF,
        TK_CF_ELSE,
        TK_CF_FOR,
        TK_CF_WHILE,
        TK_CF_DO,
        TK_CF_SWITCH,
        TK_CF_CASE,
        TK_CF_DEFAULT,
        TK_CF_BREAK,
        TK_CF_CONTINUE,
        TK_CF_RETURN,
        TK_CF_DISCARD,
        TK_BRACKET_OPEN,
        TK_BRACKET_CLOSE,
        TK_CURLY_BRACKET_OPEN,
        TK_CURLY_BRACKET_CLOSE,
        TK_PARENTHESIS_OPEN,
        TK_PARENTHESIS_CLOSE,
        TK_QUESTION,
        TK_COMMA,
        TK_COLON,
        TK_SEMICOLON,
        TK_PERIOD,
        TK_UNIFORM,
        TK_UNIFORM_GROUP,
        TK_INSTANCE,
        TK_GLOBAL,
        TK_VARYING,
        TK_ARG_IN,
        TK_ARG_OUT,
        TK_ARG_INOUT,
        TK_RENDER_MODE,
        TK_STENCIL_MODE,
        TK_HINT_DEFAULT_WHITE_TEXTURE,
        TK_HINT_DEFAULT_BLACK_TEXTURE,
        TK_HINT_DEFAULT_TRANSPARENT_TEXTURE,
        TK_HINT_NORMAL_TEXTURE,
        TK_HINT_ROUGHNESS_NORMAL_TEXTURE,
        TK_HINT_ROUGHNESS_R,
        TK_HINT_ROUGHNESS_G,
        TK_HINT_ROUGHNESS_B,
        TK_HINT_ROUGHNESS_A,
        TK_HINT_ROUGHNESS_GRAY,
        TK_HINT_ANISOTROPY_TEXTURE,
        TK_HINT_SOURCE_COLOR,
        TK_HINT_COLOR_CONVERSION_DISABLED,
        TK_HINT_RANGE,
        TK_HINT_ENUM,
        TK_HINT_INSTANCE_INDEX,
        TK_HINT_SCREEN_TEXTURE,
        TK_HINT_NORMAL_ROUGHNESS_TEXTURE,
        TK_HINT_DEPTH_TEXTURE,
        TK_HINT_BLIT_SOURCE0,
        TK_HINT_BLIT_SOURCE1,
        TK_HINT_BLIT_SOURCE2,
        TK_HINT_BLIT_SOURCE3,
        TK_FILTER_NEAREST,
        TK_FILTER_LINEAR,
        TK_FILTER_NEAREST_MIPMAP,
        TK_FILTER_LINEAR_MIPMAP,
        TK_FILTER_NEAREST_MIPMAP_ANISOTROPIC,
        TK_FILTER_LINEAR_MIPMAP_ANISOTROPIC,
        TK_REPEAT_ENABLE,
        TK_REPEAT_DISABLE,
        TK_HINT_NO_STORAGE,
        TK_HINT_NO_EDITOR,
        TK_SHADER_TYPE,
        TK_CURSOR,
        TK_ERROR,
        TK_EOF,
        TK_MAX
    };

/* COMPILER */

// lame work around to Apple defining this as a macro in 10.12 SDK
#ifdef TYPE_BOOL
#undef TYPE_BOOL
#endif

    enum DataType {
        TYPE_VOID,
        TYPE_BOOL,
        TYPE_BVEC2,
        TYPE_BVEC3,
        TYPE_BVEC4,
        TYPE_INT,
        TYPE_IVEC2,
        TYPE_IVEC3,
        TYPE_IVEC4,
        TYPE_UINT,
        TYPE_UVEC2,
        TYPE_UVEC3,
        TYPE_UVEC4,
        TYPE_FLOAT,
        TYPE_VEC2,
        TYPE_VEC3,
        TYPE_VEC4,
        TYPE_MAT2,
        TYPE_MAT3,
        TYPE_MAT4,
        TYPE_SAMPLER2D,
        TYPE_ISAMPLER2D,
        TYPE_USAMPLER2D,
        TYPE_SAMPLER2DARRAY,
        TYPE_ISAMPLER2DARRAY,
        TYPE_USAMPLER2DARRAY,
        TYPE_SAMPLER3D,
        TYPE_ISAMPLER3D,
        TYPE_USAMPLER3D,
        TYPE_SAMPLERCUBE,
        TYPE_SAMPLERCUBEARRAY,
        TYPE_SAMPLEREXT,
        TYPE_STRUCT,
        TYPE_MAX
    };

    enum DataPrecision {
        PRECISION_LOWP,
        PRECISION_MEDIUMP,
        PRECISION_HIGHP,
        PRECISION_DEFAULT,
    };

    enum DataInterpolation {
        INTERPOLATION_FLAT,
        INTERPOLATION_SMOOTH,
        INTERPOLATION_DEFAULT,
    };

    enum Operator {
        OP_EQUAL,
        OP_NOT_EQUAL,
        OP_LESS,
        OP_LESS_EQUAL,
        OP_GREATER,
        OP_GREATER_EQUAL,
        OP_AND,
        OP_OR,
        OP_NOT,
        OP_NEGATE,
        OP_ADD,
        OP_SUB,
        OP_MUL,
        OP_DIV,
        OP_MOD,
        OP_SHIFT_LEFT,
        OP_SHIFT_RIGHT,
        OP_ASSIGN,
        OP_ASSIGN_ADD,
        OP_ASSIGN_SUB,
        OP_ASSIGN_MUL,
        OP_ASSIGN_DIV,
        OP_ASSIGN_MOD,
        OP_ASSIGN_SHIFT_LEFT,
        OP_ASSIGN_SHIFT_RIGHT,
        OP_ASSIGN_BIT_AND,
        OP_ASSIGN_BIT_OR,
        OP_ASSIGN_BIT_XOR,
        OP_BIT_AND,
        OP_BIT_OR,
        OP_BIT_XOR,
        OP_BIT_INVERT,
        OP_INCREMENT,
        OP_DECREMENT,
        OP_SELECT_IF,
        OP_SELECT_ELSE, // used only internally, then only IF appears with 3 arguments
        OP_POST_INCREMENT,
        OP_POST_DECREMENT,
        OP_CALL,
        OP_CONSTRUCT,
        OP_STRUCT,
        OP_INDEX,
        OP_EMPTY,
        OP_MAX
    };

    enum FlowOperation {
        FLOW_OP_IF,
        FLOW_OP_RETURN,
        FLOW_OP_FOR,
        FLOW_OP_WHILE,
        FLOW_OP_DO,
        FLOW_OP_BREAK,
        FLOW_OP_SWITCH,
        FLOW_OP_CASE,
        FLOW_OP_DEFAULT,
        FLOW_OP_CONTINUE,
        FLOW_OP_DISCARD
    };

    enum ArgumentQualifier {
        ARGUMENT_QUALIFIER_IN,
        ARGUMENT_QUALIFIER_OUT,
        ARGUMENT_QUALIFIER_INOUT,
    };

    enum SubClassTag {
        TAG_GLOBAL,
        TAG_ARRAY,
    };

    enum TextureFilter {
        FILTER_NEAREST,
        FILTER_LINEAR,
        FILTER_NEAREST_MIPMAP,
        FILTER_LINEAR_MIPMAP,
        FILTER_NEAREST_MIPMAP_ANISOTROPIC,
        FILTER_LINEAR_MIPMAP_ANISOTROPIC,
        FILTER_DEFAULT,
    };

    enum TextureRepeat {
        REPEAT_DISABLE,
        REPEAT_ENABLE,
        REPEAT_DEFAULT,
    };

    enum { MAX_INSTANCE_UNIFORM_INDICES = 16 };

    struct VaryingFunctionNames {
        std::string fragment;
        std::string vertex;
        std::string light;
        VaryingFunctionNames() {
            fragment = "fragment";
            vertex = "vertex";
            light = "light";
        }
    };

    union Scalar {
        bool boolean = false;
        float real;
        std::int32_t sint;
        std::uint32_t uint;
    };

    struct Node {
        Node *next = nullptr;

        enum Type {
            NODE_TYPE_SHADER,
            NODE_TYPE_FUNCTION,
            NODE_TYPE_BLOCK,
            NODE_TYPE_VARIABLE,
            NODE_TYPE_VARIABLE_DECLARATION,
            NODE_TYPE_CONSTANT,
            NODE_TYPE_OPERATOR,
            NODE_TYPE_CONTROL_FLOW,
            NODE_TYPE_MEMBER,
            NODE_TYPE_ARRAY,
            NODE_TYPE_ARRAY_CONSTRUCT,
            NODE_TYPE_STRUCT,
        };

        Type type;

        virtual DataType GetDatatype() const { return TYPE_VOID; }
        virtual std::string GetDatatypeName() const { return ""; }
        virtual int GetArraySize() const { return 0; }
        virtual bool IsIndexed() const { return false; }
        virtual std::vector<Scalar> GetValues() const { return std::vector<Scalar>(); }

        Node(Type t) : type(t) {}
        virtual ~Node() {}
    };

    template <typename T> T *AllocNode() {
        T *node = new T;
        node->next = m_Nodes;
        m_Nodes = node;
        return node;
    }

    Node *m_Nodes = nullptr;

    struct OperatorNode : public Node {
        DataType returnCache = TYPE_VOID;
        DataPrecision returnPrecisionCache = PRECISION_DEFAULT;
        int returnArraySize = 0;
        Operator op = OP_EQUAL;
        std::string structName;
        std::vector<Node *> arguments;
        std::vector<Scalar> values;

        virtual DataType GetDatatype() const override { return returnCache; }
        virtual std::string GetDatatypeName() const override { return std::string(structName); }
        virtual int GetArraySize() const override { return returnArraySize; }
        virtual bool IsIndexed() const override { return op == OP_INDEX; }
        virtual std::vector<Scalar> GetValues() const override { return values; }

        OperatorNode() : Node(NODE_TYPE_OPERATOR) {}
    };

    struct VariableNode : public Node {
        DataType datatypeCache = TYPE_VOID;
        std::string name;
        std::string rname;
        std::string structName;
        bool isConst = false;
        bool isLocal = false;

        virtual DataType GetDatatype() const override { return datatypeCache; }
        virtual std::string GetDatatypeName() const override { return std::string(structName); }

        VariableNode() : Node(NODE_TYPE_VARIABLE) {}
    };

    struct VariableDeclarationNode : public Node {
        DataPrecision precision = PRECISION_DEFAULT;
        DataType datatype = TYPE_VOID;
        std::string structName;
        bool isConst = false;

        struct Declaration {
            std::string name;
            std::uint32_t size = 0U;
            Node *sizeExpression = nullptr;
            std::vector<Node *> initializer;
            bool singleExpression = false;
        };
        std::vector<Declaration> declarations;

        virtual DataType GetDatatype() const override { return datatype; }

        VariableDeclarationNode() : Node(NODE_TYPE_VARIABLE_DECLARATION) {}
    };

    struct ArrayNode : public Node {
        DataType datatypeCache = TYPE_VOID;
        std::string structName;
        std::string name;
        Node *indexExpression = nullptr;
        Node *callExpression = nullptr;
        Node *assignExpression = nullptr;
        bool isConst = false;
        int arraySize = 0;
        bool isLocal = false;

        virtual DataType GetDatatype() const override {
            return callExpression ? callExpression->GetDatatype() : datatypeCache;
        }
        virtual std::string GetDatatypeName() const override {
            return callExpression ? callExpression->GetDatatypeName() : std::string(structName);
        }
        virtual int GetArraySize() const override {
            return (indexExpression || callExpression) ? 0 : arraySize;
        }
        virtual bool IsIndexed() const override { return indexExpression != nullptr; }

        ArrayNode() : Node(NODE_TYPE_ARRAY) {}
    };

    struct ArrayConstructNode : public Node {
        DataType datatype = TYPE_VOID;
        std::string structName;
        std::vector<Node *> initializer;

        virtual DataType GetDatatype() const override { return datatype; }
        virtual std::string GetDatatypeName() const override { return structName; }
        virtual int GetArraySize() const override { return initializer.size(); }

        ArrayConstructNode() : Node(NODE_TYPE_ARRAY_CONSTRUCT) {}
    };

    struct ConstantNode : public Node {
        DataType datatype = TYPE_VOID;
        std::string structName = "";
        int arraySize = 0;

        std::vector<Scalar> values;
        std::vector<VariableDeclarationNode::Declaration> arrayDeclarations;

        virtual DataType GetDatatype() const override { return datatype; }
        virtual std::string GetDatatypeName() const override { return structName; }
        virtual int GetArraySize() const override { return arraySize; }
        virtual std::vector<Scalar> GetValues() const override { return values; }

        ConstantNode() : Node(NODE_TYPE_CONSTANT) {}
    };

    struct FunctionNode;

    struct BlockNode : public Node {
        FunctionNode *parentFunction = nullptr;
        BlockNode *parentBlock = nullptr;

        enum BlockType {
            BLOCK_TYPE_STANDARD,
            BLOCK_TYPE_FOR_INIT,
            BLOCK_TYPE_FOR_CONDITION,
            BLOCK_TYPE_FOR_EXPRESSION,
            BLOCK_TYPE_SWITCH,
            BLOCK_TYPE_CASE,
            BLOCK_TYPE_DEFAULT,
        };

        int blockType = BLOCK_TYPE_STANDARD;
        SubClassTag blockTag = SubClassTag::TAG_GLOBAL;

        struct Variable {
            DataType type;
            std::string structName;
            DataPrecision precision;
            int line; // for completion
            int arraySize;
            bool isConst;
            std::vector<Scalar> values;
        };

        std::unordered_map<std::string, Variable> variables;
        std::list<Node *> statements;
        bool singleStatement = false;
        bool useCommaBetweenStatements = false;
        bool useOpEval = true;

        DataType expectedType = TYPE_VOID;
        std::unordered_set<int> constants;

        BlockNode() : Node(NODE_TYPE_BLOCK) {}
    };

    struct ControlFlowNode : public Node {
        FlowOperation flowOp = FLOW_OP_IF;
        std::vector<Node *> expressions;
        std::vector<BlockNode *> blocks;

        ControlFlowNode() : Node(NODE_TYPE_CONTROL_FLOW) {}
    };

    struct MemberNode : public Node {
        DataType basetype = TYPE_VOID;
        bool basetypeConst = false;
        std::string baseStructName;
        DataPrecision precision = PRECISION_DEFAULT;
        DataType datatype = TYPE_VOID;
        int arraySize = 0;
        std::string structName;
        std::string name;
        Node *owner = nullptr;
        Node *indexExpression = nullptr;
        Node *assignExpression = nullptr;
        Node *callExpression = nullptr;
        bool hasSwizzlingDuplicates = false;

        virtual DataType GetDatatype() const override {
            return callExpression ? callExpression->GetDatatype() : datatype;
        }
        virtual std::string GetDatatypeName() const override {
            return callExpression ? callExpression->GetDatatypeName() : std::string(structName);
        }
        virtual int GetArraySize() const override {
            return (indexExpression || callExpression) ? 0 : arraySize;
        }
        virtual bool IsIndexed() const override {
            return indexExpression != nullptr || callExpression != nullptr;
        }

        MemberNode() : Node(NODE_TYPE_MEMBER) {}
    };

    struct StructNode : public Node {
        std::list<MemberNode *> members;
        StructNode() : Node(NODE_TYPE_STRUCT) {}
    };

    struct ShaderNode : public Node {
        struct Constant {
            std::string name;
            DataType type;
            std::string structName;
            DataPrecision precision;
            Node *initializer = nullptr;
            int arraySize;
        };

        struct Function {
            std::string name;
            std::string rname;
            FunctionNode *function = nullptr;
            std::unordered_set<std::string> usesFunction;
            bool callable;
        };

        struct Struct {
            std::string name;
            StructNode *shaderStruct = nullptr;
        };

        struct Varying {
            enum Stage {
                STAGE_UNKNOWN,
                STAGE_VERTEX,
                STAGE_FRAGMENT,
            };

            Stage stage = STAGE_UNKNOWN;
            DataType type = TYPE_VOID;
            DataInterpolation interpolation = INTERPOLATION_FLAT;
            DataPrecision precision = PRECISION_DEFAULT;
            int arraySize = 0;
            TkPos tkpos;

            std::uint32_t GetSize() const {
                std::uint32_t size = 1;
                if (arraySize > 0) {
                    size = (std::uint32_t)arraySize;
                }

                switch (type) {
                case TYPE_MAT2:
                    size *= 2;
                    break;
                case TYPE_MAT3:
                    size *= 3;
                    break;
                case TYPE_MAT4:
                    size *= 4;
                    break;
                default:
                    break;
                }
                return size;
            }

            Varying() {}
        };

        struct Uniform {
            enum Hint {
                HINT_NONE,
                HINT_RANGE,
                HINT_ENUM,
                HINT_SOURCE_COLOR,
                HINT_COLOR_CONVERSION_DISABLED,
                HINT_NORMAL,
                HINT_ROUGHNESS_NORMAL,
                HINT_ROUGHNESS_R,
                HINT_ROUGHNESS_G,
                HINT_ROUGHNESS_B,
                HINT_ROUGHNESS_A,
                HINT_ROUGHNESS_GRAY,
                HINT_DEFAULT_BLACK,
                HINT_DEFAULT_WHITE,
                HINT_DEFAULT_TRANSPARENT,
                HINT_ANISOTROPY,
                HINT_SCREEN_TEXTURE,
                HINT_BLIT_SOURCE0,
                HINT_BLIT_SOURCE1,
                HINT_BLIT_SOURCE2,
                HINT_BLIT_SOURCE3,
                HINT_NORMAL_ROUGHNESS_TEXTURE,
                HINT_DEPTH_TEXTURE,
                HINT_MAX
            };

            enum Scope {
                SCOPE_LOCAL,
                SCOPE_INSTANCE,
                SCOPE_GLOBAL,
            };

            int order = 0;
            int propOrder = 0;
            int textureOrder = 0;
            int textureBinding = 0;
            DataType type = TYPE_VOID;
            DataPrecision precision = PRECISION_DEFAULT;
            int arraySize = 0;
            std::vector<Scalar> defaultValue;
            Scope scope = SCOPE_LOCAL;
            Hint hint = HINT_NONE;
            bool useColor = false;
            TextureFilter filter = FILTER_DEFAULT;
            TextureRepeat repeat = REPEAT_DEFAULT;
            float hintRange[3];
            std::vector<std::string> hintEnumNames;
            std::uint32_t propertyUsage = PROPERTY_USAGE_DEFAULT;
            int instanceIndex = 0;
            std::string group;

            inline bool IsTexture() const {
                // Order is assigned to -1 for texture uniforms.
                return order < 0;
            }

            Uniform() {
                hintRange[0] = 0.0f;
                hintRange[1] = 1.0f;
                hintRange[2] = 0.001f;
            }
        };

        std::unordered_map<std::string, Constant> constants;
        std::unordered_map<std::string, Varying> varyings;
        std::unordered_map<std::string, Uniform> uniforms;
        std::unordered_map<std::string, Struct> structs;
        std::unordered_map<std::string, Function> functions;
        std::vector<std::string> renderModes;
        std::vector<std::string> stencilModes;
        int stencilReference = -1;

        std::vector<Function> vfunctions;
        std::vector<Constant> vconstants;
        std::vector<Struct> vstructs;

        ShaderNode() : Node(NODE_TYPE_SHADER) {}
    };

    struct FunctionNode : public Node {
        struct Argument {
            ArgumentQualifier qualifier;
            std::string name;
            DataType type;
            std::string structName;
            DataPrecision precision;
            // for passing textures as arguments
            bool texArgumentCheck = false;
            TextureFilter texArgumentFilter;
            TextureRepeat texArgumentRepeat;
            bool texBuiltinCheck = false;
            std::string texBuiltin;
            ShaderNode::Uniform::Hint texHint = ShaderNode::Uniform::HINT_NONE;
            bool isConst = false;
            int arraySize = 0;

            std::unordered_map<std::string, std::unordered_set<int>> texArgumentConnect;
        };

        std::string name;
        std::string rname;
        DataType returnType = TYPE_VOID;
        std::string returnStructName;
        DataPrecision returnPrecision = PRECISION_DEFAULT;
        int returnArraySize = 0;
        std::vector<Argument> arguments;
        BlockNode *body = nullptr;
        bool canDiscard = false;

        virtual DataType GetDatatype() const override { return returnType; }
        virtual std::string GetDatatypeName() const override {
            return std::string(returnStructName);
        }
        virtual int GetArraySize() const override { return returnArraySize; }

        FunctionNode() : Node(NODE_TYPE_FUNCTION) {}
    };

    struct UniformOrderComparator {
        inline bool operator()(const std::pair<std::string, int> &A,
                               const std::pair<std::string, int> &B) const {
            return A.second < B.second;
        }
    };

    struct Expression {
        bool isOp;
        union {
            Operator op;
            Node *node = nullptr;
        };
    };

    struct ExpressionInfo {
        std::vector<Expression> *expression = nullptr;
        TokenType ttBreak = TK_EMPTY;
        bool isLastExpr = false;
    };

    struct VarInfo {
        std::string name;
        DataType type;
    };

    enum CompletionType {
        COMPLETION_NONE,
        COMPLETION_SHADER_TYPE,
        COMPLETION_RENDER_MODE,
        COMPLETION_STENCIL_MODE,
        COMPLETION_MAIN_FUNCTION,
        COMPLETION_IDENTIFIER,
        COMPLETION_FUNCTION_CALL,
        COMPLETION_CALL_ARGUMENTS,
        COMPLETION_INDEX,
        COMPLETION_STRUCT,
        COMPLETION_HINT,
    };

    struct Token {
        TokenType type;
        std::string text;
        double constant;
        std::uint16_t line;
        bool IsIntegerConstant() const {
            return type == TK_INT_CONSTANT || type == TK_UINT_CONSTANT;
        }
    };

    static std::string GetOperatorText(Operator op);
    static std::string GetTokenText(Token token);

    static bool IsTokenDatatype(TokenType inType);
    static bool IsTokenVariableDatatype(TokenType inType);
    static DataType GetTokenDatatype(TokenType inType);
    static bool IsTokenInterpolation(TokenType inType);
    static DataInterpolation GetTokenInterpolation(TokenType inType);
    static bool IsTokenPrecision(TokenType inType);
    static bool IsTokenArgQual(TokenType inType);
    static DataPrecision GetTokenPrecision(TokenType inType);
    static std::string GetPrecisionName(DataPrecision inType);
    static std::string GetInterpolationName(DataInterpolation interpolation);
    static std::string GetDatatypeName(DataType inType);
    static std::string GetUniformHintName(ShaderNode::Uniform::Hint hint);
    static std::string GetTextureFilterName(TextureFilter filter);
    static std::string GetTextureRepeatName(TextureRepeat repeat);
    static std::string GetUnsetPropertyUsageName(PropertyUsageFlags usage);
    static bool IsTokenNonvoidDatatype(TokenType inType);
    static bool IsTokenOperator(TokenType inType);
    static bool IsTokenOperatorAssign(TokenType inType);
    static bool IsTokenHint(TokenType inType);

    static bool ConvertOperator(const OperatorNode *op, DataType toType, Scalar *value = nullptr,
                                bool inConstructor = false);
    static bool ConvertConstant(const ConstantNode *inConstant, DataType toType, Scalar *value = nullptr,
                                bool inConstructor = false);
    static bool ConvertScalar(DataType fromType, DataType toType, const Scalar *scalar = nullptr,
                              Scalar *value = nullptr);
    static bool ConvertBooleanScalar(DataType fromType, DataType toType, const Scalar *scalar = nullptr,
                                     Scalar *value = nullptr);

    static DataType GetScalarType(DataType inType);
    static int GetCardinality(DataType inType);
    static bool IsScalarType(DataType inType);
    static bool IsFloatType(DataType inType);
    static bool IsSamplerType(DataType inType);
    static bool IsHintColor(ShaderNode::Uniform::Hint hint);
    // Godot's three Variant helpers, on the typed shader value: a constant's (a uniform default's) value, a type's
    // default value and a uniform's property info.
    static ShaderValue ConstantValueToVariant(const std::vector<Scalar> &value, DataType type, int arraySize,
                                              ShaderNode::Uniform::Hint hint = ShaderNode::Uniform::HINT_NONE);
    static ShaderValue GetDefaultDatatypeValue(DataType type, int arraySize, ShaderNode::Uniform::Hint hint);
    static PropertyInfo UniformToPropertyInfo(const ShaderNode::Uniform &uniform);
    static std::uint32_t GetDatatypeSize(DataType inType);
    static std::uint32_t GetDatatypeComponentCount(DataType inType);

    static void GetKeywordList(std::list<std::string> *outKeywords);
    static bool IsControlFlowKeyword(std::string keyword);
    static void GetBuiltinFuncs(std::list<std::string> *outKeywords);

    struct BuiltInInfo {
        DataType type = TYPE_VOID;
        bool constant = false;
        std::vector<Scalar> values;

        BuiltInInfo() {}

        BuiltInInfo(DataType inType, bool inConstant = false,
                    const std::vector<Scalar> &inValues = {})
            : type(inType), constant(inConstant), values(inValues) {}
    };

    struct StageFunctionInfo {
        struct Argument {
            std::string name;
            DataType type;

            Argument(const std::string &inName = std::string(), DataType inType = TYPE_VOID) {
                name = inName;
                type = inType;
            }
        };

        std::vector<Argument> arguments;
        DataType returnType = TYPE_VOID;
        std::string skipFunction;
    };

    struct ModeInfo {
        std::string name;
        std::vector<std::string> options;

        ModeInfo() {}

        ModeInfo(const std::string &inName) : name(inName) {}

        ModeInfo(const std::string &inName, const std::string &arg1, const std::string &arg2)
            : name(inName) {
            options.push_back(arg1);
            options.push_back(arg2);
        }

        ModeInfo(const std::string &inName, const std::string &arg1, const std::string &arg2,
                 const std::string &arg3)
            : name(inName) {
            options.push_back(arg1);
            options.push_back(arg2);
            options.push_back(arg3);
        }

        ModeInfo(const std::string &inName, const std::string &arg1, const std::string &arg2,
                 const std::string &arg3, const std::string &arg4)
            : name(inName) {
            options.push_back(arg1);
            options.push_back(arg2);
            options.push_back(arg3);
            options.push_back(arg4);
        }

        ModeInfo(const std::string &inName, const std::string &arg1, const std::string &arg2,
                 const std::string &arg3, const std::string &arg4, const std::string &arg5)
            : name(inName) {
            options.push_back(arg1);
            options.push_back(arg2);
            options.push_back(arg3);
            options.push_back(arg4);
            options.push_back(arg5);
        }

        ModeInfo(const std::string &inName, const std::string &arg1, const std::string &arg2,
                 const std::string &arg3, const std::string &arg4, const std::string &arg5,
                 const std::string &arg6)
            : name(inName) {
            options.push_back(arg1);
            options.push_back(arg2);
            options.push_back(arg3);
            options.push_back(arg4);
            options.push_back(arg5);
            options.push_back(arg6);
        }

        ModeInfo(const std::string &inName, std::initializer_list<std::string> args)
            : name(inName) {
            for (const std::string &arg : args) {
                options.push_back(arg);
            }
        }
    };

    struct FunctionInfo {
        std::unordered_map<std::string, BuiltInInfo> builtIns;
        std::unordered_map<std::string, StageFunctionInfo> stageFunctions;

        bool canDiscard = false;
        bool mainFunction = false;
    };
    static bool
    HasBuiltin(const std::unordered_map<std::string, ShaderLanguage::FunctionInfo> &functions,
               const std::string &name, bool checkGlobalFuncs = false);

    // Godot's function pointer: a function here, so that the compiler gives one bound to its material storage (D110).
    using GlobalShaderUniformGetTypeFunc = std::function<DataType(const std::string &name)>;

    struct FilePosition {
        std::string file;
        int line = 0;
    };

  private:
    struct KeyWord {
        TokenType token;
        const char *text;
        std::uint32_t flags;
        const std::vector<std::string> excludedShaderTypes;
        const std::vector<std::string> excludedFunctions;
    };

    static const KeyWord m_KeywordList[];

    GlobalShaderUniformGetTypeFunc m_GlobalShaderUniformGetTypeFunc = nullptr;

    bool m_ErrorSet = false;
    std::string m_ErrorStr;
    int m_ErrorLine = 0;

    std::vector<FilePosition> m_IncludePositions;
    std::unordered_set<std::string> m_IncludeMarkersHandled;
    std::unordered_map<std::string, int> m_FunctionOverloadCount;

    // Additional function information (eg. call hierarchy). No need to expose it to compiler.
    struct CallInfo {
        struct Item {
            enum ItemType {
                ITEM_TYPE_BUILTIN,
                ITEM_TYPE_VARYING,
            } type;

            TkPos pos;

            Item() {}
            Item(ItemType inType, TkPos inPos) : type(inType), pos(inPos) {}
        };

        std::string name;
        std::list<std::pair<std::string, Item>> usesRestrictedItems;
        std::list<CallInfo *> calls;
    };

    std::map<std::string, CallInfo> m_CallsInfo;

    struct Usage {
        int declLine;
        bool used = false;
        Usage(int inDeclLine = -1) { declLine = inDeclLine; }
    };

    std::unordered_map<std::string, Usage> m_UsedConstants;
    std::unordered_map<std::string, Usage> m_UsedVaryings;
    std::unordered_map<std::string, Usage> m_UsedUniforms;
    std::unordered_map<std::string, Usage> m_UsedFunctions;
    std::unordered_map<std::string, Usage> m_UsedStructs;
    std::unordered_map<ShaderWarning::Code, std::unordered_map<std::string, Usage> *>
        m_WarningsCheckMap;

    std::unordered_map<std::string, std::unordered_map<std::string, Usage>> m_UsedLocalVars;
    std::unordered_map<ShaderWarning::Code,
                       std::unordered_map<std::string, std::unordered_map<std::string, Usage>> *>
        m_WarningsCheckMap2;

    std::list<ShaderWarning> m_Warnings;

    bool m_CheckWarnings = false;
    std::uint32_t m_WarningFlags = 0;

    void AddLineWarning(ShaderWarning::Code code, const std::string &subject = "",
                        const std::vector<std::string> &extraArgs = std::vector<std::string>()) {
        m_Warnings.push_back(ShaderWarning(code, m_TkLine, subject, extraArgs));
    }
    void AddGlobalWarning(ShaderWarning::Code code, const std::string &subject = "",
                          const std::vector<std::string> &extraArgs = std::vector<std::string>()) {
        m_Warnings.push_back(ShaderWarning(code, -1, subject, extraArgs));
    }
    void AddWarning(ShaderWarning::Code code, int line, const std::string &subject = "",
                    const std::vector<std::string> &extraArgs = std::vector<std::string>()) {
        m_Warnings.push_back(ShaderWarning(code, line, subject, extraArgs));
    }
    void CheckWarningAccums();

    std::string m_Code;
    int m_CharIdx = 0;
    int m_TkLine = 0;

    std::string m_ShaderTypeIdentifier;
    std::string m_CurrentFunction;
    bool m_IsConstDecl = false;
    std::string m_LastName;
    bool m_IsShaderInc = false;

    std::string m_CurrentUniformGroupName;

    VaryingFunctionNames m_VaryingFunctionNames;
    std::uint32_t m_BaseVaryingIndex = 0;

    TkPos GetTkpos() {
        TkPos tkp;
        tkp.charIdx = m_CharIdx;
        tkp.tkLine = m_TkLine;
        return tkp;
    }

    void SetTkpos(TkPos pos) {
        m_CharIdx = pos.charIdx;
        m_TkLine = pos.tkLine;
    }

    void SetError(const std::string &str) {
        if (m_ErrorSet) {
            return;
        }

        m_ErrorLine = m_TkLine;
        m_ErrorSet = true;
        m_ErrorStr = str;
        m_IncludePositions[m_IncludePositions.size() - 1].line = m_TkLine;
    }

    void SetExpectedError(const std::string &what) {
        SetError(std::format(("Expected a '{}'."), what));
    }

    void SetExpectedError(const std::string &first, const std::string second) {
        SetError(std::format(("Expected a '{}' or '{}'."), first, second));
    }

    void SetExpectedAfterError(const std::string &what, const std::string &after) {
        SetError(std::format(("Expected a '{}' after '{}'."), what, after));
    }

    void SetRedefinitionError(const std::string &what) {
        SetError(std::format(("Redefinition of '{}'."), what));
    }

    void SetParsingError() { SetError("Parser bug."); }

    static const char *m_TokenNames[TK_MAX];

    Token MakeToken(TokenType type, const std::string &text = std::string());
    Token GetToken();
    bool LookupNext(Token &outTk);
    Token Peek();

    ShaderNode *m_Shader = nullptr;

    enum IdentifierType {
        IDENTIFIER_FUNCTION,
        IDENTIFIER_UNIFORM,
        IDENTIFIER_VARYING,
        IDENTIFIER_FUNCTION_ARGUMENT,
        IDENTIFIER_LOCAL_VAR,
        IDENTIFIER_BUILTIN_VAR,
        IDENTIFIER_CONSTANT,
        IDENTIFIER_MAX,
    };

    IdentifierType m_LastType = IDENTIFIER_MAX;

    bool FindIdentifier(const BlockNode *block, bool allowReassign,
                        const FunctionInfo &functionInfo, const std::string &identifier,
                        DataType *outDataType = nullptr, IdentifierType *outType = nullptr,
                        bool *outIsConst = nullptr, int *outArraySize = nullptr,
                        std::string *outStructName = nullptr,
                        std::vector<Scalar> *outConstantValues = nullptr);
    void ParseUsedIdentifier(const std::string &identifier, IdentifierType type,
                             const std::string &function);
    bool IsOperatorAssign(Operator op) const;
    bool ValidateAssign(Node *node, const FunctionInfo &functionInfo,
                        std::string *outMessage = nullptr);
    bool ValidateOperator(const BlockNode *block, const FunctionInfo &functionInfo,
                          OperatorNode *op, DataType *outRetType = nullptr,
                          int *outRetSize = nullptr, std::string *outRetStructName = nullptr);

    std::vector<Scalar> GetNodeValues(const BlockNode *block, const FunctionInfo &functionInfo,
                                      Node *node);
    bool EvalOperator(const BlockNode *block, const FunctionInfo &functionInfo, OperatorNode *op);
    Scalar EvalUnaryScalar(const Scalar &a, Operator op, DataType retType);
    Scalar EvalScalar(const Scalar &a, const Scalar &b, Operator op, DataType retType,
                      bool &outIsValid);
    std::vector<Scalar> EvalUnaryVector(const std::vector<Scalar> &va, DataType retType,
                                        Operator op);
    std::vector<Scalar> EvalVector(const std::vector<Scalar> &va, const std::vector<Scalar> &vb,
                                   DataType leftType, DataType rightType, DataType retType,
                                   Operator op, bool &outIsValid);
    std::vector<Scalar> EvalVectorTransform(const std::vector<Scalar> &va,
                                            const std::vector<Scalar> &vb, DataType leftType,
                                            DataType rightType, DataType retType);

    struct BuiltinEntry {
        const char *name;
    };

    struct BuiltinFuncDef {
        enum { MAX_ARGS = 5 };
        const char *name;
        DataType rettype;
        const DataType args[MAX_ARGS];
        const char *argsNames[MAX_ARGS];
        SubClassTag tag;
        bool highEnd;
    };

    struct BuiltinFuncOutArgs { // arguments used as out in built in functions
        enum { MAX_ARGS = 2 };
        const char *name;
        const int arguments[MAX_ARGS];
    };

    struct BuiltinFuncConstArgs {
        const char *name;
        int arg;
        int min;
        int max;
    };

    CompletionType m_CompletionType;
    ShaderNode::Uniform::Hint m_CurrentUniformHint = ShaderNode::Uniform::HINT_NONE;
    TextureFilter m_CurrentUniformFilter = FILTER_DEFAULT;
    TextureRepeat m_CurrentUniformRepeat = REPEAT_DEFAULT;
    bool m_CurrentUniformInstanceIndexDefined = false;
    std::uint32_t m_CurrentPropertyUsage = PROPERTY_USAGE_DEFAULT;
    int m_CompletionLine = 0;
    BlockNode *m_CompletionBlock = nullptr;
    DataType m_CompletionBase;
    bool m_CompletionBaseArray = false;
    SubClassTag m_CompletionClass;
    std::string m_CompletionFunction;
    std::string m_CompletionStruct;
    int m_CompletionArgument = 0;

    std::uint32_t m_KeywordCompletionContext;

    const std::unordered_map<std::string, FunctionInfo> *m_Stages = nullptr;
    bool m_IsSupportedFragOnlyFuncs = false;
    bool m_IsDiscardSupported = false;

    bool GetCompletableIdentifier(BlockNode *block, CompletionType type, std::string &identifier);
    static const BuiltinFuncDef m_BuiltinFuncDefs[];
    static const std::unordered_set<std::string> &GlobalFuncSet();
    static const BuiltinFuncOutArgs m_BuiltinFuncOutArgs[];
    static const BuiltinFuncConstArgs m_BuiltinFuncConstArgs[];
    static const BuiltinEntry m_BuiltinVectorizedConstructors[];
    static const BuiltinEntry m_FragOnlyFuncDefs[];

    static bool m_IsConstSuffixLutInitialized;

    ShaderStatus ValidatePrecision(DataType type, DataPrecision precision);
    bool CompareDatatypes(DataType datatypeA, std::string datatypeNameA, int arraySizeA,
                          DataType datatypeB, std::string datatypeNameB, int arraySizeB);
    bool CompareDatatypesInNodes(Node *a, Node *b);

    bool ValidateFunctionCall(BlockNode *block, const FunctionInfo &functionInfo,
                              OperatorNode *func, DataType *outRetType, std::string *outRetTypeStr,
                              bool *outIsCustomFunction = nullptr);
    bool ParseFunctionArguments(BlockNode *block, const FunctionInfo &functionInfo,
                                OperatorNode *func, int *outCompleteArg = nullptr);
    ShaderNode::Uniform::Hint SanitizeHint(ShaderNode::Uniform::Hint hint);
    bool PropagateFunctionCallSamplerUniformSettings(const std::string &name, int argument,
                                                     TextureFilter filter, TextureRepeat repeat,
                                                     ShaderNode::Uniform::Hint hint);
    bool PropagateFunctionCallSamplerBuiltinReference(const std::string &name, int argument,
                                                      const std::string &builtin);
    bool ValidateVaryingAssign(ShaderNode::Varying &varying, std::string *outMessage);
    bool CheckNodeConstness(const Node *node) const;

    bool CheckRestrictedFunc(const std::string &name, const std::string &currentFunction) const;
    bool ValidateRestrictedFunc(const std::string &callName, const CallInfo *funcInfo,
                                bool isBuiltinHint = false);

    Node *ParseExpression(BlockNode *block, const FunctionInfo &functionInfo,
                          const ExpressionInfo *previousExpressionInfo = nullptr);
    ShaderStatus ParseArraySize(BlockNode *block, const FunctionInfo &functionInfo,
                                bool forbidUnknownSize, Node **outSizeExpression, int *outArraySize,
                                bool *outUnknownSize);
    Node *ParseArrayConstructor(BlockNode *block, const FunctionInfo &functionInfo);
    Node *ParseArrayConstructor(BlockNode *block, const FunctionInfo &functionInfo, DataType type,
                                const std::string &structName, int arraySize);
    ShaderLanguage::Node *ReduceExpression(BlockNode *block, ShaderLanguage::Node *node);

    Node *ParseAndReduceExpression(BlockNode *block, const FunctionInfo &functionInfo,
                                   const ExpressionInfo *previousExpressionInfo = nullptr);
    ShaderStatus ParseBlock(BlockNode *block, const FunctionInfo &functionInfo,
                            bool justOne = false, bool canBreak = false, bool canContinue = false);
    std::string GetShaderTypeList(const std::unordered_set<std::string> &inShaderTypes) const;
    std::string GetQualifierStr(ArgumentQualifier qualifier) const;

    bool ParseNumericConstantExpression(const FunctionInfo &functionInfo, float &outConstant);
    ShaderStatus ParseShader(const std::unordered_map<std::string, FunctionInfo> &inFunctions,
                             const std::vector<ModeInfo> &inRenderModes,
                             const std::vector<ModeInfo> &inStencilModes,
                             const std::unordered_set<std::string> &inShaderTypes);

    ShaderStatus FindLastFlowOpInBlock(BlockNode *block, FlowOperation op);
    ShaderStatus FindLastFlowOpInOp(ControlFlowNode *flow, FlowOperation op);

    ShaderStatus ParseShaderMode(bool isStencil, const std::vector<ModeInfo> &modes,
                                 std::unordered_map<std::string, std::string> &outDefinedModes);

  public:
    // Godot's get_warnings_ptr (the list's first element, which the editor walks): here the list.
    const std::list<ShaderWarning> &GetWarnings() const { return m_Warnings; }

    void EnableWarningChecking(bool enabled);
    bool IsWarningCheckingEnabled() const;

    void SetWarningFlags(std::uint32_t flags);
    std::uint32_t GetWarningFlags() const;

    // static void get_keyword_list(ShaderType p_type,std::list<std::string> *p_keywords);

    void Clear();

    static std::string GetShaderType(const std::string &code);
    static bool IsBuiltinVecConstructor(const std::string &name);
    static bool IsBuiltinFuncOutParameter(const std::string &name, int param);

    struct ShaderCompileInfo {
        std::unordered_map<std::string, FunctionInfo> functions;
        std::vector<ModeInfo> renderModes;
        std::vector<ModeInfo> stencilModes;
        VaryingFunctionNames varyingFunctionNames;
        std::unordered_set<std::string> shaderTypes;
        GlobalShaderUniformGetTypeFunc globalShaderUniformTypeFunc = nullptr;
        bool isInclude = false;
        std::uint32_t baseVaryingIndex = 0;
    };

    ShaderStatus Compile(const std::string &code, const ShaderCompileInfo &info);
#if RUNIC_DEVELOPMENT_BUILD
    // The editor's code completion at the cursor (the byte 0xFF in code): the options, or the call hint of the call
    // the cursor is in (Godot's TOOLS_ENABLED; here development builds, D84).
    ShaderStatus Complete(const std::string &code, const ShaderCompileInfo &info,
                          std::list<EditorLanguage::CompletionOption> *outOptions, std::string &outCallHint);
#endif

    std::string GetErrorText();
    std::vector<FilePosition> GetIncludePositions();
    CompletionType GetCompletionType() const { return m_CompletionType; }
    int GetErrorLine();

    ShaderNode *GetShader();

    std::string TokenDebug(const std::string &code);

    ShaderLanguage();
    ~ShaderLanguage();
};

} // namespace Runic::Renderer::Detail
