// REN-2: GLSL to SPIR-V through glslang, and the line an error is on.

#include "Shaders/GlslCompiler.hpp"

#include <gtest/gtest.h>

#include <array>
#include <string>

using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;

namespace {

constexpr std::uint32_t kSpirvMagic = 0x07230203;

constexpr const char *kVertex = R"(#version 450
layout(location = 0) in vec2 position;
void main() { gl_Position = vec4(position, 0.0, 1.0); }
)";

} // namespace

TEST(GlslCompiler, CompilesAStageToSpirv) {
    const SpirvResult result = CompileGlsl(ShaderStage::Vertex, kVertex);
    ASSERT_TRUE(result.Succeeded());
    EXPECT_EQ(result.spirv.front(), kSpirvMagic);
    EXPECT_TRUE(result.diagnostics.empty());
}

TEST(GlslCompiler, ReportsTheLineOfAnError) {
    const SpirvResult result = CompileGlsl(ShaderStage::Fragment, R"(#version 450
layout(location = 0) out vec4 color;
void main() {
    color = undeclared_value;
}
)");
    EXPECT_FALSE(result.Succeeded());
    ASSERT_FALSE(result.diagnostics.empty());
    EXPECT_EQ(result.diagnostics.front().line, 4);
    EXPECT_NE(result.diagnostics.front().message.find("undeclared_value"), std::string::npos);
}

TEST(GlslCompiler, NamesTheFileALineDirectiveStandsFor) {
    const std::array<std::string, 2> names{"engine:test_main.glsl", "engine:test_include.glsl"};
    const SpirvResult result = CompileGlsl(ShaderStage::Fragment, R"(#version 450
layout(location = 0) out vec4 color;
#line 7 1
void main() { color = vec4(missing); }
)",
                                           names);
    ASSERT_FALSE(result.diagnostics.empty());
    EXPECT_EQ(result.diagnostics.front().file, "engine:test_include.glsl");
    EXPECT_EQ(result.diagnostics.front().line, 7);
}

TEST(GlslCompiler, CompilesAComputeStage) {
    const SpirvResult result = CompileGlsl(ShaderStage::Compute, R"(#version 450
layout(local_size_x = 1) in;
layout(set = 0, binding = 0, std430) buffer Values { uint values[]; } values;
void main() { values.values[0] += 1u; }
)");
    EXPECT_TRUE(result.Succeeded());
}
