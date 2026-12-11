// REN-2: Godot's shader preprocessor in Runic types: macros, conditions, includes and errors.

#include "Shaders/ShaderExpression.hpp"
#include "Shaders/ShaderPreprocessor.hpp"

#include <gtest/gtest.h>

#include <map>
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
    result.status = preprocessor.Preprocess(code, "engine:test_material.gdshader", result.code,
                                            &result.error, &result.errorPositions);
    return result;
}

// The code without its spaces: Godot pads what a macro expands to with spaces.
std::string WithoutSpaces(std::string code) {
    std::erase(code, ' ');
    return code;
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

TEST(ShaderPreprocessor, ReportsAnErrorWithItsLine) {
    const Preprocessed result = Preprocess("float a;\n#if\n#endif\n");
    EXPECT_NE(result.status, ShaderStatus::Ok);
    EXPECT_FALSE(result.error.empty());
    ASSERT_FALSE(result.errorPositions.empty());
    EXPECT_EQ(result.errorPositions.back().line, 2);
}

TEST(ShaderPreprocessor, AMissingIncludeAndACycleAreErrors) {
    EXPECT_NE(Preprocess("#include \"engine:test_missing.gdshaderinc\"\n").status, ShaderStatus::Ok);
    const Preprocessed cycle =
        Preprocess("#include \"a\"\n", {{"a", "#include \"b\"\n"}, {"b", "#include \"a\"\n"}});
    EXPECT_NE(cycle.status, ShaderStatus::Ok);
}
