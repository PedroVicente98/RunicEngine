// REN-2: Godot's shader preprocessor in Runic types: macros, conditions, includes and errors; REN-6 checkpoint 1,
// step 4: Godot 4.8's two entry points (the runtime's and the editor's, with its completion) and Godot's own tests
// (tests/servers/rendering/test_shader_preprocessor.cpp, 4.8), each under its Godot name; step 7, part 3: the
// conditions on Godot's Expression, against the verdicts of Godot 4.8's binary.

#include "Shaders/ShaderExpression.hpp"
#include "Shaders/ShaderPreprocessor.hpp"
#include "Shaders/ShaderStrings.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace Runic::Renderer::Detail;
using Runic::Renderer::ShaderValue;

namespace {

ShaderIncludeLoader MemoryLoader(std::map<std::string, std::string> files) {
    return [files = std::move(files)](std::string_view path,
                                      std::string_view) -> std::optional<ShaderSource> {
        const auto found = files.find(std::string(path));
        if (found == files.end()) {
            return std::nullopt;
        }
        return ShaderSource{found->first, found->second};
    };
}

struct Preprocessed {
    ShaderStatus status = ShaderStatus::Ok;
    std::string code;
    std::string error;
    std::list<ShaderPreprocessor::FilePosition> errorPositions;
};

Preprocessed Preprocess(const std::string &code, std::map<std::string, std::string> includes = {}) {
    ShaderPreprocessor preprocessor(MemoryLoader(std::move(includes)));
    Preprocessed result;
    result.status = preprocessor.Preprocess(code, "engine:test_material.gdshader", result.code);
    return result;
}

#if RUNIC_DEVELOPMENT_BUILD
struct EditorPreprocessed : Preprocessed {
    std::list<ShaderPreprocessor::Region> regions;
    std::list<EditorLanguage::CompletionOption> options;
    std::list<EditorLanguage::CompletionOption> defines;
};

EditorPreprocessed
PreprocessForEditor(const std::string &code, std::map<std::string, std::string> includes = {},
                    const ShaderPreprocessor::IncludeCompletionFunction &includeCompletion = nullptr) {
    ShaderPreprocessor preprocessor(MemoryLoader(std::move(includes)));
    EditorPreprocessed result;
    result.status = preprocessor.PreprocessForEditor(code, "engine:test_material.gdshader", result.code, &result.error,
                                                     &result.errorPositions, &result.regions, &result.options,
                                                     &result.defines, includeCompletion);
    return result;
}

bool HasOption(const std::list<EditorLanguage::CompletionOption> &options, const std::string &name,
               EditorLanguage::CompletionKind kind) {
    return std::ranges::any_of(options, [&](const EditorLanguage::CompletionOption &option) {
        return option.display == name && option.kind == kind;
    });
}
#endif

// The code without its spaces: Godot pads what a macro expands to with spaces.
std::string WithoutSpaces(std::string code) {
    std::erase(code, ' ');
    return code;
}

// Godot's compact_spaces (tests/servers/rendering/test_shader_preprocessor.cpp, 4.8): the lines without the empty
// ones (split drops them; a line of one space is erased), each without the spaces that join nothing.
bool IsVariableChar(unsigned char c) { return std::isalnum(c) || c == '_'; }

bool IsOperatorChar(unsigned char c) {
    return (c == '*') || (c == '+') || (c == '-') || (c == '/') || ((c >= '<') && (c <= '>'));
}

std::string RemoveSpaces(const std::string &line) {
    std::string result;
    unsigned char last = 0;
    bool hasRemoved = false;
    for (const char ch : line) {
        const auto c = static_cast<unsigned char>(ch);
        if (std::isblank(c)) {
            hasRemoved = true;
        } else {
            if (hasRemoved) {
                if ((IsVariableChar(c) && IsVariableChar(last)) || (IsOperatorChar(c) && IsOperatorChar(last))) {
                    result.push_back(' ');
                }
                hasRemoved = false;
            }
            result.push_back(ch);
            last = c;
        }
    }
    return result;
}

std::string CompactSpaces(const std::string &code) {
    std::string result;
    std::size_t start = 0;
    bool first = true;
    while (start <= code.size()) {
        std::size_t end = code.find('\n', start);
        if (end == std::string::npos) {
            end = code.size();
        }
        const std::string line = code.substr(start, end - start);
        if (!line.empty() && line != " ") {
            if (!first) {
                result.push_back('\n');
            }
            result += RemoveSpaces(line);
            first = false;
        }
        start = end + 1;
    }
    return result;
}

// What Godot's Expression gives a condition, as the preprocessor reads it: parsed from ShaderExpression's tokens, then
// executed with no input and no instance, its error not shown.
ExpressionValue Evaluate(std::string_view condition) {
    ShaderExpression expression;
    EXPECT_EQ(expression.Parse(condition), ShaderStatus::Ok) << condition << ": " << expression.GetErrorText();
    return expression.Execute({}, false);
}

std::int64_t EvaluateInt(std::string_view condition) {
    const ExpressionValue value = Evaluate(condition);
    EXPECT_EQ(value.GetType(), ShaderValue::INT) << condition;
    return value.GetType() == ShaderValue::INT ? value.GetInt() : 0;
}

bool EvaluateBool(std::string_view condition) {
    const ExpressionValue value = Evaluate(condition);
    EXPECT_EQ(value.GetType(), ShaderValue::BOOL) << condition;
    return value.GetType() == ShaderValue::BOOL && value.GetBool();
}

// Godot 4.8's verdicts on the conditions of Tests/References/shader_conditions (render.gd): for each condition, the
// code Godot's Shader resource handed its server, once with the condition in a #if and once in a #elif.
struct ConditionVerdict {
    std::string condition;
    bool asElif = false;
    std::string code;
};

std::vector<ConditionVerdict> ReadConditionVerdicts() {
    std::ifstream file(std::filesystem::path(RUNIC_RENDERER_TEST_REFERENCES_DIR) / "shader_conditions" /
                       "conditions_reference.txt");
    std::vector<ConditionVerdict> verdicts;
    std::string condition;
    std::vector<std::string> lines;
    const auto flush = [&] {
        if (verdicts.empty() || lines.empty()) {
            return;
        }
        std::string code;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            code += (i == 0 ? "" : "\n") + lines[i];
        }
        verdicts.back().code = code;
        lines.clear();
    };
    for (std::string line; std::getline(file, line);) {
        if (line.starts_with("condition ")) {
            flush();
            condition = line.substr(std::string_view("condition ").size());
        } else if (line == "if" || line == "elif") {
            flush();
            verdicts.push_back({condition, line == "elif", {}});
        } else if (line.starts_with("|")) {
            lines.push_back(line.size() > 2 ? line.substr(2) : std::string());
        }
    }
    flush();
    return verdicts;
}

// render.gd's shader: the macros A (3), F(x) ((x) * 2) and EMPTY, then the condition in a #if, or in a #elif after a
// #if 0.
std::string ConditionShader(const std::string &condition, bool asElif) {
    std::string code = "shader_type spatial;\n#define A 3\n#define F(x) ((x) * 2)\n#define EMPTY\n";
    code += asElif ? "#if 0\nconst int BRANCH = 0;\n#elif " + condition + "\n" : "#if " + condition + "\n";
    code += "const int BRANCH = 1;\n#else\nconst int BRANCH = 2;\n#endif\n";
    return code;
}

} // namespace

TEST(ShaderExpression, FollowsGodotsPriorities) {
    EXPECT_EQ(EvaluateInt("1 + 2 * 3"), 7);
    EXPECT_EQ(EvaluateInt("(1 + 2) * 3"), 9);
    EXPECT_EQ(EvaluateInt("10 - 4 - 3"), 3);
    EXPECT_EQ(EvaluateInt("2 * 3 % 4"), 2); // one priority, left to right
    EXPECT_EQ(EvaluateInt("1 << 4 | 1"), 17);
    EXPECT_EQ(EvaluateInt("-2 * 3"), -6);
    EXPECT_TRUE(EvaluateBool("!1 == 2")); // ! binds looser than ==: !(1 == 2)
    EXPECT_TRUE(EvaluateBool("2 > 1 && 0 || 1"));
    EXPECT_EQ(EvaluateInt("0x10 + 0b11"), 19);
    EXPECT_TRUE(EvaluateBool("true && !false"));
}

// Godot's bug, kept (P96): its tokenizer reads on past '^' and '~', so the operator is lost, and the value after it is
// no operator, which ends the expression.
TEST(ShaderExpression, LosesCaretAndTildeAsGodotDoes) {
    EXPECT_EQ(EvaluateInt("6 ^ 3"), 6);
    EXPECT_EQ(EvaluateInt("0 ^ 1"), 0);
    EXPECT_EQ(EvaluateInt("~0"), 0);
    EXPECT_EQ(EvaluateInt("~1"), 1);
}

// Godot's Variant operators: an integer and a boolean neither compare nor add, and the failed execution's value is nil.
TEST(ShaderExpression, TypesTheValuesAsGodotsVariantDoes) {
    ShaderExpression expression;
    ASSERT_EQ(expression.Parse("1 == true"), ShaderStatus::Ok);
    EXPECT_EQ(expression.Execute({}, false).GetType(), ShaderValue::NIL);
    EXPECT_TRUE(expression.HasExecuteFailed());
    EXPECT_EQ(expression.GetErrorText(), "Invalid operands to operator ==, int and bool.");
    ASSERT_EQ(expression.Parse("true + true"), ShaderStatus::Ok);
    EXPECT_EQ(expression.Execute({}, false).GetType(), ShaderValue::NIL);
    EXPECT_TRUE(EvaluateBool("1 == 1 == true"));
    EXPECT_FALSE(EvaluateBool("!5"));
    EXPECT_FALSE(EvaluateBool("true < false"));
}

// An evaluator writes its error's text into the result (variant_op.h): at the root the execution's value is that text,
// which Godot's preprocessor takes as true; deeper, the execution stops with a nil value.
TEST(ShaderExpression, GivesAnEvaluatorsErrorTextAtTheRoot) {
    ShaderExpression expression;
    ASSERT_EQ(expression.Parse("1 / 0"), ShaderStatus::Ok);
    const ExpressionValue value = expression.Execute({}, false);
    ASSERT_EQ(value.GetType(), ShaderValue::STRING);
    EXPECT_EQ(value.GetString(), "Division by zero error");
    EXPECT_TRUE(value.Booleanize());
    EXPECT_TRUE(expression.HasExecuteFailed());
    EXPECT_EQ(expression.GetErrorText(), "Invalid operands to operator /, int and int.");
    ASSERT_EQ(expression.Parse("1 / 0 + 1"), ShaderStatus::Ok);
    EXPECT_EQ(expression.Execute({}, false).GetType(), ShaderValue::NIL);
    ASSERT_EQ(expression.Parse("1 << -1"), ShaderStatus::Ok);
    EXPECT_EQ(expression.Execute({}, false).GetString(),
              "Invalid operands for bit shifting. Only positive operands are supported.");
}

TEST(ShaderExpression, RefusesWhatItCannotParseOrExecute) {
    ShaderExpression expression;
    EXPECT_EQ(expression.Parse("1.5 > 1"), ShaderStatus::InvalidParameter);
    EXPECT_EQ(expression.GetErrorText(),
              "Floating-point number operations are not supported by the shader preprocessor.");
    EXPECT_EQ(expression.Parse("(1"), ShaderStatus::InvalidParameter);
    EXPECT_EQ(expression.GetErrorText(), "Expected ')'");
    EXPECT_EQ(expression.Parse("+1"), ShaderStatus::InvalidParameter);
    EXPECT_EQ(expression.GetErrorText(), "Expected expression.");
    EXPECT_EQ(expression.Parse("1 + !0"), ShaderStatus::InvalidParameter);
    EXPECT_EQ(expression.GetErrorText(), "Unexpected two consecutive operators.");
    EXPECT_EQ(expression.Parse("1 ! 2"), ShaderStatus::InvalidParameter);
    EXPECT_EQ(expression.GetErrorText(), "Yet another parser bug....");
    EXPECT_EQ(expression.Parse("1 = 1"), ShaderStatus::InvalidParameter);
    EXPECT_EQ(expression.GetErrorText(), "Expected '='.");
    EXPECT_EQ(expression.Parse("1 [ 2"), ShaderStatus::InvalidParameter);
    EXPECT_EQ(expression.GetErrorText(), "Unexpected character.");
    // An identifier is ASCII (D154): Godot reads this one as an identifier, which then fails to execute.
    EXPECT_EQ(expression.Parse("\xC3\xB1"), ShaderStatus::InvalidParameter);
    // An identifier is a member of the instance, which is never passed.
    ASSERT_EQ(expression.Parse("UNDEFINED_NAME"), ShaderStatus::Ok);
    EXPECT_EQ(expression.Execute({}, false).GetType(), ShaderValue::NIL);
    EXPECT_EQ(expression.GetErrorText(), "self can't be used because instance is null (not passed)");
    ASSERT_EQ(expression.Parse("UNDEFINED_NAME(1)"), ShaderStatus::Ok);
    EXPECT_EQ(expression.Execute({}, false).GetType(), ShaderValue::NIL);
}

// Godot's String::to_int, hex_to_int and bin_to_int, as the tokenizer gives them a number's text.
TEST(ShaderExpression, ReadsNumbersAsGodotsStringDoes) {
    EXPECT_EQ(ToInt("12abc"), 12);
    EXPECT_EQ(ToInt("1-2"), 12);
    EXPECT_EQ(ToInt("-12"), -12);
    EXPECT_EQ(ToInt("12.9"), 12);
    EXPECT_EQ(ToInt("9223372036854775807"), INT64_MAX);
    EXPECT_EQ(ToInt("-9223372036854775808"), INT64_MIN);
    EXPECT_EQ(ToInt("99999999999999999999"), INT64_MAX); // from the 20th digit, Godot checks
    EXPECT_EQ(ToInt("9999999999999999999"), static_cast<std::int64_t>(9999999999999999999ULL)); // 19: it wraps
    EXPECT_EQ(HexToInt("0x7FFFFFFFFFFFFFFF"), INT64_MAX);
    EXPECT_EQ(HexToInt("-0x8000000000000000"), INT64_MIN);
    EXPECT_EQ(HexToInt("0xFFFFFFFFFFFFFFFF"), INT64_MAX);
    EXPECT_EQ(HexToInt("0x"), 0); // two characters: no prefix, and the x is invalid
    EXPECT_EQ(HexToInt("ff"), 255);
    EXPECT_EQ(BinToInt("0b101"), 5);
    EXPECT_EQ(BinToInt("0b"), 0);
    EXPECT_EQ(BinToInt("0b102"), 0);
    EXPECT_EQ(BinToInt("-0b11"), -3);
}

TEST(ShaderPreprocessor, ExpandsMacrosAndKeepsTheLines) {
    const Preprocessed result = Preprocess("#define SCALE 2.0\n#define MUL(a, b) ((a) * (b))\n"
                                    "float x = MUL(SCALE, 3.0);\n");
    ASSERT_EQ(result.status, ShaderStatus::Ok) << result.error;
    EXPECT_NE(WithoutSpaces(result.code).find("floatx=((2.0)*(3.0));"), std::string::npos)
        << result.code;
    // The directives' lines stay (empty), so the parser's line numbers are the file's.
    EXPECT_EQ(std::count(result.code.begin(), result.code.end(), '\n'), 3);
}

TEST(ShaderPreprocessor, EvaluatesConditions) {
    const Preprocessed result =
        Preprocess("#define LEVEL 3\n"
            "#if LEVEL > 2 && defined(LEVEL)\nint high;\n#else\nint low;\n#endif\n"
            "#ifdef MISSING\nint missing;\n#elif CURRENT_RENDERER == RENDERER_FORWARD_PLUS\n"
            "int forward_plus;\n#endif\n");
    ASSERT_EQ(result.status, ShaderStatus::Ok) << result.error;
    EXPECT_NE(result.code.find("int high;"), std::string::npos);
    EXPECT_EQ(result.code.find("int low;"), std::string::npos);
    EXPECT_EQ(result.code.find("int missing;"), std::string::npos);
    EXPECT_NE(result.code.find("int forward_plus;"), std::string::npos);
}

// Godot 4.8's own verdicts (Tests/References/shader_conditions): the code Godot's Shader resource handed its server is
// the preprocessed code, or the code as written when Godot's preprocessor failed; Runic's preprocessor gives the same
// code, or fails on the same condition.
TEST(ShaderPreprocessor, DecidesConditionsAsGodot48Does) {
    const std::vector<ConditionVerdict> verdicts = ReadConditionVerdicts();
    ASSERT_EQ(verdicts.size(), 202U); // 101 conditions, each in a #if and in a #elif
    int refused = 0;
    for (const ConditionVerdict &verdict : verdicts) {
        const std::string source = ConditionShader(verdict.condition, verdict.asElif);
        const Preprocessed result = Preprocess(source);
        const std::string where = (verdict.asElif ? "#elif " : "#if ") + verdict.condition;
        if (verdict.code == source) {
            EXPECT_NE(result.status, ShaderStatus::Ok) << where << ": Godot refused it";
            ++refused;
        } else {
            ASSERT_EQ(result.status, ShaderStatus::Ok) << where << ": Godot took it";
            EXPECT_EQ(result.code, verdict.code) << where;
        }
    }
    EXPECT_GT(refused, 0);
}

TEST(ShaderPreprocessor, IncludesFilesThroughTheLoader) {
    const Preprocessed result =
        Preprocess("#include \"engine:test_common.gdshaderinc\"\nfloat y = COMMON_VALUE;\n",
            {{"engine:test_common.gdshaderinc", "#define COMMON_VALUE 4.0\nfloat shared;\n"}});
    ASSERT_EQ(result.status, ShaderStatus::Ok) << result.error;
    EXPECT_NE(result.code.find("float shared;"), std::string::npos);
    EXPECT_NE(WithoutSpaces(result.code).find("floaty=4.0;"), std::string::npos) << result.code;
    EXPECT_NE(result.code.find("@@>engine:test_common.gdshaderinc"), std::string::npos);
}

// The runtime's entry point (Godot's Shader::set_code): on an error the result stays as it was.
TEST(ShaderPreprocessor, AnErrorLeavesTheResultAsItWas) {
    ShaderPreprocessor preprocessor;
    const std::string code = "float a;\n#if\n#endif\n";
    std::string result = code;
    EXPECT_NE(preprocessor.Preprocess(code, "engine:test_material.gdshader", result), ShaderStatus::Ok);
    EXPECT_EQ(result, code);
}

TEST(ShaderPreprocessor, ListsTheFilesItIncluded) {
    ShaderPreprocessor preprocessor(MemoryLoader({{"engine:test_common.gdshaderinc", "float shared;\n"}}));
    std::string result;
    std::set<std::string> includes;
    ASSERT_EQ(preprocessor.Preprocess("#include \"engine:test_common.gdshaderinc\"\n", "engine:test_material.gdshader",
                                      result, &includes),
              ShaderStatus::Ok);
    EXPECT_EQ(includes, std::set<std::string>{"engine:test_common.gdshaderinc"});
}

// Godot's text ends with a null, which ends a directive on the last line as a line feed does (P39).
TEST(ShaderPreprocessor, ADirectiveOnTheLastLineKeepsItsBody) {
    const Preprocessed result = Preprocess("float a = VALUE;\n#define VALUE 2.0");
    ASSERT_EQ(result.status, ShaderStatus::Ok);
    const Preprocessed used = Preprocess("#define VALUE 2.0\nfloat a = VALUE;");
    ASSERT_EQ(used.status, ShaderStatus::Ok);
    EXPECT_NE(WithoutSpaces(used.code).find("floata=2.0;"), std::string::npos) << used.code;
    const Preprocessed condition = Preprocess("#define LEVEL 3\n#if LEVEL > 2\nint high;\n#endif");
    ASSERT_EQ(condition.status, ShaderStatus::Ok) << condition.error;
    EXPECT_NE(condition.code.find("int high;"), std::string::npos);
}

#if RUNIC_DEVELOPMENT_BUILD
TEST(ShaderPreprocessor, ReportsAnErrorWithItsLine) {
    const EditorPreprocessed result = PreprocessForEditor("float a;\n#if\n#endif\n");
    EXPECT_NE(result.status, ShaderStatus::Ok);
    EXPECT_FALSE(result.error.empty());
    ASSERT_FALSE(result.errorPositions.empty());
    EXPECT_EQ(result.errorPositions.back().line, 2);
}

TEST(ShaderPreprocessor, GivesTheEditorTheRegionsAConditionDisables) {
    const EditorPreprocessed result = PreprocessForEditor("#ifdef MISSING\nfloat a;\n#else\nfloat b;\n#endif\n");
    ASSERT_EQ(result.status, ShaderStatus::Ok) << result.error;
    // The lines count from 0 (Godot's text editor's): "float a;" is line 1, "float b;" line 3.
    ASSERT_EQ(result.regions.size(), 2u);
    EXPECT_FALSE(result.regions.front().enabled);
    EXPECT_EQ(result.regions.front().fromLine, 1);
    EXPECT_EQ(result.regions.front().toLine, 1);
    EXPECT_TRUE(result.regions.back().enabled);
    EXPECT_EQ(result.regions.back().fromLine, 3);
    EXPECT_EQ(result.regions.back().toLine, 3);
}

// The cursor (the byte 0xFF) after '#': the directives, without "defined".
TEST(ShaderPreprocessor, CompletesADirective) {
    const EditorPreprocessed result = PreprocessForEditor("#\xFF\n");
    EXPECT_TRUE(HasOption(result.options, "ifdef", EditorLanguage::CompletionKind::PLAIN_TEXT));
    EXPECT_TRUE(HasOption(result.options, "else", EditorLanguage::CompletionKind::PLAIN_TEXT));
    EXPECT_FALSE(HasOption(result.options, "defined", EditorLanguage::CompletionKind::PLAIN_TEXT));
}

TEST(ShaderPreprocessor, CompletesAConditionWithTheDefines) {
    const EditorPreprocessed result = PreprocessForEditor("#define LEVEL 3\n#if \xFF\n#endif\n");
    EXPECT_TRUE(HasOption(result.options, "defined", EditorLanguage::CompletionKind::PLAIN_TEXT));
    EXPECT_TRUE(HasOption(result.options, "LEVEL", EditorLanguage::CompletionKind::CONSTANT));
    EXPECT_TRUE(HasOption(result.options, "CURRENT_RENDERER", EditorLanguage::CompletionKind::CONSTANT));
    EXPECT_TRUE(HasOption(result.defines, "LEVEL", EditorLanguage::CompletionKind::CONSTANT));
}

TEST(ShaderPreprocessor, CompletesAPragmaAndAnIncludePath) {
    EXPECT_TRUE(HasOption(PreprocessForEditor("#pragma \xFF\n").options, "disable_preprocessor",
                          EditorLanguage::CompletionKind::PLAIN_TEXT));
    const EditorPreprocessed include =
        PreprocessForEditor("#include \"\xFF\"\n", {}, [](std::list<EditorLanguage::CompletionOption> *options) {
            options->emplace_back("engine:test_common.gdshaderinc", EditorLanguage::CompletionKind::FILE_PATH);
        });
    EXPECT_TRUE(
        HasOption(include.options, "engine:test_common.gdshaderinc", EditorLanguage::CompletionKind::FILE_PATH));
}
#endif // RUNIC_DEVELOPMENT_BUILD

TEST(ShaderPreprocessor, AMissingIncludeAndACycleAreErrors) {
    EXPECT_NE(Preprocess("#include \"engine:test_missing.gdshaderinc\"\n").status, ShaderStatus::Ok);
    const Preprocessed cycle =
        Preprocess("#include \"a\"\n", {{"a", "#include \"b\"\n"}, {"b", "#include \"a\"\n"}});
    EXPECT_NE(cycle.status, ShaderStatus::Ok);
}

// Godot 4.8's "[ShaderPreprocessor] Simple defines".
TEST(ShaderPreprocessor, SimpleDefines) {
    const std::string code = "#define X 1.0 // comment\n"
                             "#define Y mix\n"
                             "#define Z X\n"
                             "\n"
                             "#define func0 \\\n"
                             "  vec3 my_fun(vec3 arg) {\\\n"
                             "    return pow(arg, 2.2);\\\n"
                             "  }\n"
                             "\n"
                             "func0\n"
                             "\n"
                             "fragment() {\n"
                             "  ALBEDO = vec3(X);\n"
                             "  float x = Y(0., Z, X);\n"
                             "  #undef X\n"
                             "  float X = x;\n"
                             "  x = -Z;\n"
                             "}\n";
    const std::string expected = "vec3 my_fun(vec3 arg) { return pow(arg, 2.2); }\n"
                                 "\n"
                                 "fragment() {\n"
                                 "  ALBEDO = vec3( 1.0 );\n"
                                 "  float x = mix(0., 1.0 , 1.0 );\n"
                                 "  float X = x;\n"
                                 "  x = -X;\n"
                                 "}\n";
    const Preprocessed result = Preprocess(code);
    ASSERT_EQ(result.status, ShaderStatus::Ok);
    EXPECT_EQ(CompactSpaces(result.code), CompactSpaces(expected));
}

// Godot 4.8's "[ShaderPreprocessor] Avoid merging adjacent tokens".
TEST(ShaderPreprocessor, AvoidMergingAdjacentTokens) {
    const std::string code = "#define X -10\n"
                             "#define Y(s) s\n"
                             "\n"
                             "fragment() {\n"
                             "  float v = 1.0-X-Y(-2);\n"
                             "}\n";
    const std::string expected = "fragment() {\n"
                                 "  float v = 1.0 - -10 - -2;\n"
                                 "}\n";
    const Preprocessed result = Preprocess(code);
    ASSERT_EQ(result.status, ShaderStatus::Ok);
    EXPECT_EQ(CompactSpaces(result.code), CompactSpaces(expected));
}

// Godot 4.8's "[ShaderPreprocessor] Complex defines".
TEST(ShaderPreprocessor, ComplexDefines) {
    const std::string code = "const float X = 2.0;\n"
                             "#define A(X) X*2.\n"
                             "#define X 1.0\n"
                             "#define Y Z(X, W)\n"
                             "#define Z max\n"
                             "#define C(X, Y) Z(A(Y), B(X))\n"
                             "#define W -X\n"
                             "#define B(X) X*3.\n"
                             "\n"
                             "fragment() {\n"
                             "  float x = Y;\n"
                             "  float y = C(5., 7.0);\n"
                             "}\n";
    const std::string expected = "const float X = 2.0;\n"
                                 "fragment() {\n"
                                 "  float x = max(1.0, - 1.0);\n"
                                 "  float y = max(7.0*2. , 5.*3.);\n"
                                 "}\n";
    const Preprocessed result = Preprocess(code);
    ASSERT_EQ(result.status, ShaderStatus::Ok);
    EXPECT_EQ(CompactSpaces(result.code), CompactSpaces(expected));
}

// Godot 4.8's "[ShaderPreprocessor] Concatenation".
TEST(ShaderPreprocessor, Concatenation) {
    const std::string code = "fragment() {\n"
                             "  #define X 1 // this is fine ##\n"
                             "  #define y 2\n"
                             "  #define z 3##.## 1## 4 ## 59\n"
                             "  #define Z(y) X ## y\n"
                             "  #define Z2(y) y##X\n"
                             "  #define W(y) X, y\n"
                             "  #define A(x) fl## oat a = 1##x ##.3  ##  x\n"
                             "  #define C(x, y) x##.##y\n"
                             "  #define J(x) x##=\n"
                             "  float Z(y) = 1.2;\n"
                             "  float Z(z) = 2.3;\n"
                             "  float Z2(y) = z;\n"
                             "  float Z2(z) = 2.3;\n"
                             "  int b = max(W(3));\n"
                             "  Xy J(+) b J(=) 3 ? 0.1 : 0.2;\n"
                             "  A(9);\n"
                             "  Xy = C(X, y);\n"
                             "}\n";
    const std::string expected = "fragment() {\n"
                                 "  float Xy = 1.2;\n"
                                 "  float Xz = 2.3;\n"
                                 "  float yX = 3.1459;\n"
                                 "  float zX = 2.3;\n"
                                 "  int b = max(1, 3);\n"
                                 "  Xy += b == 3 ? 0.1 : 0.2;\n"
                                 "  float a = 19.39;\n"
                                 "  Xy = 1.2;\n"
                                 "}\n";
    const Preprocessed result = Preprocess(code);
    ASSERT_EQ(result.status, ShaderStatus::Ok);
    EXPECT_EQ(CompactSpaces(result.code), CompactSpaces(expected));
}

// Godot 4.8's "[ShaderPreprocessor] Nested concatenation": ## expands a neighbouring macro, which Godot's preprocessor
// does not do yet (Godot's test checks that the result differs, "TODO: Reverse the check when/if this is changed").
TEST(ShaderPreprocessor, NestedConcatenation) {
    const std::string code = "fragment() {\n"
                             "  vec2 X = vec2(0);\n"
                             "  #define X 1\n"
                             "  #define y 2\n"
                             "  #define B(x, y) C(x, y)\n"
                             "  #define C(x, y) x##.##y\n"
                             "  C(X, y) = B(X, y);\n"
                             "}\n";
    const std::string expected = "fragment() {\n"
                                 "  vec2 X = vec2(0);\n"
                                 "  X.y = 1.2;\n"
                                 "}\n";
    const Preprocessed result = Preprocess(code);
    ASSERT_EQ(result.status, ShaderStatus::Ok);
    EXPECT_NE(CompactSpaces(result.code), CompactSpaces(expected));
}

// Godot 4.8's "[ShaderPreprocessor] Concatenation sorting network".
TEST(ShaderPreprocessor, ConcatenationSortingNetwork) {
    const std::string code = "fragment() {\n"
                             "  #define ARR(X) test##X\n"
                             "  #define ACMP(a, b) ARR(a) > ARR(b)\n"
                             "  #define ASWAP(a, b) tmp = ARR(b); ARR(b) = ARR(a); ARR(a) = tmp;\n"
                             "  #define ACSWAP(a, b) if(ACMP(a, b)) { ASWAP(a, b) }\n"
                             "  float test0 = 1.2;\n"
                             "  float test1 = 0.34;\n"
                             "  float test3 = 0.8;\n"
                             "  float test4 = 2.9;\n"
                             "  float tmp;\n"
                             "  ACSWAP(0,2)\n"
                             "  ACSWAP(1,3)\n"
                             "  ACSWAP(0,1)\n"
                             "  ACSWAP(2,3)\n"
                             "  ACSWAP(1,2)\n"
                             "}\n";
    const std::string expected = "fragment() {\n"
                                 "  float test0 = 1.2;\n"
                                 "  float test1 = 0.34;\n"
                                 "  float test3 = 0.8;\n"
                                 "  float test4 = 2.9;\n"
                                 "  float tmp;\n"
                                 "  if(test0 > test2) { tmp = test2; test2 = test0; test0 = tmp; }\n"
                                 "  if(test1 > test3) { tmp = test3; test3 = test1; test1 = tmp; }\n"
                                 "  if(test0 > test1) { tmp = test1; test1 = test0; test0 = tmp; }\n"
                                 "  if(test2 > test3) { tmp = test3; test3 = test2; test2 = tmp; }\n"
                                 "  if(test1 > test2) { tmp = test2; test2 = test1; test1 = tmp; }\n"
                                 "}\n";
    const Preprocessed result = Preprocess(code);
    ASSERT_EQ(result.status, ShaderStatus::Ok);
    EXPECT_EQ(CompactSpaces(result.code), CompactSpaces(expected));
}

// Godot 4.8's "[ShaderPreprocessor] Line continuations".
TEST(ShaderPreprocessor, JoinsLineContinuations) {
    const std::string code = "#define SAMPLE(N) vec4 tex##N = texture( \\\n"
                             "material##N \\\n"
                             ", \\\n"
                             "UV \\\n"
                             "\\\n"
                             " )\n"
                             "\n"
                             "#define FUN_FUN(n)\\\n"
                             "void fun1() { return;\\\n"
                             "}\\\n"
                             "void fun2() { return; }\n"
                             "FUN_FUN(1.0)\n"
                             "\n"
                             "#define SCALE\\\n"
                             " 0.5\n"
                             "\n"
                             "#define HALF\\\n"
                             "  (0.5)\n"
                             "\n"
                             "#define DECL float\\\n"
                             " v = 0.5;\n"
                             "\n"
                             "void fragment() {\n"
                             "  DECL\n"
                             "  SAMPLE(0);\n"
                             "  ALBEDO = vec3(SCALE);\n"
                             "  ALBEDO = vec3(HALF);\n"
                             "}\n";
    const std::string expected = "void fun1() { return;}"
                                 "void fun2() { return; }\n"
                                 "\n"
                                 "void fragment() {\n"
                                 "  float v = 0.5;\n"
                                 "  vec4 tex0 = texture( material0 , UV  );\n"
                                 "  ALBEDO = vec3(0.5);\n"
                                 "  ALBEDO = vec3((0.5));\n"
                                 "}\n";
    const Preprocessed result = Preprocess(code);
    ASSERT_EQ(result.status, ShaderStatus::Ok) << result.error;
    EXPECT_EQ(CompactSpaces(result.code), CompactSpaces(expected));
}

// Godot 4.8's "[ShaderPreprocessor] Undefined behavior": none of these is a valid concatenation nor valid shader code;
// the results do not matter, only that nothing crashes.
TEST(ShaderPreprocessor, UndefinedBehavior) {
    const std::string filename = "somefile.gdshader";
    std::string result;
    ShaderPreprocessor preprocessor;

    preprocessor.Preprocess("#define X ###\nX\n", filename, result);
    preprocessor.Preprocess("#define X ####\nX\n", filename, result);
    preprocessor.Preprocess("#define X #####\nX\n", filename, result);
    preprocessor.Preprocess("#define X 1 ### 2\nX\n", filename, result);
    preprocessor.Preprocess("#define X 1 #### 2\nX\n", filename, result);
    preprocessor.Preprocess("#define X 1 ##### 2\nX\n", filename, result);
    preprocessor.Preprocess("#define X ### 2\nX\n", filename, result);
    preprocessor.Preprocess("#define X #### 2\nX\n", filename, result);
    preprocessor.Preprocess("#define X ##### 2\nX\n", filename, result);
    preprocessor.Preprocess("#define X 1 ###\nX\n", filename, result);
    preprocessor.Preprocess("#define X 1 ####\nX\n", filename, result);
    preprocessor.Preprocess("#define X 1 #####\nX\n", filename, result);
}

// Godot 4.8's "[ShaderPreprocessor] Invalid concatenations".
TEST(ShaderPreprocessor, InvalidConcatenations) {
    const std::string filename = "somefile.gdshader";
    std::string result;
    ShaderPreprocessor preprocessor;

    EXPECT_NE(preprocessor.Preprocess("#define X ##", filename, result), ShaderStatus::Ok);
    EXPECT_NE(preprocessor.Preprocess("#define X 1 ##", filename, result), ShaderStatus::Ok);
    EXPECT_NE(preprocessor.Preprocess("#define X ## 1", filename, result), ShaderStatus::Ok);
    EXPECT_NE(preprocessor.Preprocess("#define X(y)   ##  ", filename, result), ShaderStatus::Ok);
    EXPECT_NE(preprocessor.Preprocess("#define X(y) y ##  ", filename, result), ShaderStatus::Ok);
    EXPECT_NE(preprocessor.Preprocess("#define X(y) ## y", filename, result), ShaderStatus::Ok);
}
