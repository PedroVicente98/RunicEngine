// REN-2: Godot's shader preprocessor in Runic types: macros, conditions, includes and errors; REN-6 checkpoint 1,
// step 4: Godot 4.8's two entry points (the runtime's and the editor's, with its completion) and Godot's own tests
// (tests/servers/rendering/test_shader_preprocessor.cpp, 4.8), each under its Godot name.

#include "Shaders/ShaderExpression.hpp"
#include "Shaders/ShaderPreprocessor.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <string>

using namespace Runic::Renderer::Detail;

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

std::int64_t Evaluate(std::string_view expression) {
    ShaderExpression evaluator;
    std::int64_t value = 0;
    EXPECT_EQ(evaluator.Evaluate(expression, value), ShaderStatus::Ok)
        << expression << ": " << evaluator.GetErrorText();
    return value;
}

} // namespace

TEST(ShaderExpression, FollowsGodotsPriorities) {
    EXPECT_EQ(Evaluate("1 + 2 * 3"), 7);
    EXPECT_EQ(Evaluate("(1 + 2) * 3"), 9);
    EXPECT_EQ(Evaluate("10 - 4 - 3"), 3);
    EXPECT_EQ(Evaluate("1 << 4 | 1"), 17);
    EXPECT_EQ(Evaluate("6 ^ 3"), 5);
    EXPECT_EQ(Evaluate("~0"), -1);
    EXPECT_EQ(Evaluate("-2 * 3"), -6);
    EXPECT_EQ(Evaluate("!1 == 2"), 1); // ! binds looser than ==, as in Godot's Expression
    EXPECT_EQ(Evaluate("2 > 1 && 0 || 1"), 1);
    EXPECT_EQ(Evaluate("0x10 + 0b11"), 19);
    EXPECT_EQ(Evaluate("true && !false"), 1);
}

TEST(ShaderExpression, RefusesWhatThePreprocessorCannotEvaluate) {
    ShaderExpression evaluator;
    std::int64_t value = 0;
    EXPECT_NE(evaluator.Evaluate("1.5 > 1", value), ShaderStatus::Ok);
    EXPECT_NE(evaluator.Evaluate("1 / 0", value), ShaderStatus::Ok);
    EXPECT_NE(evaluator.Evaluate("UNDEFINED_NAME", value), ShaderStatus::Ok);
    EXPECT_NE(evaluator.Evaluate("(1", value), ShaderStatus::Ok);
    EXPECT_FALSE(evaluator.GetErrorText().empty());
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
