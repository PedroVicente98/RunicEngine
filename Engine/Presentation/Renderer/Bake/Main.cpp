// runic-shader-bake (REN-2): GLSL in Godot's .glsl format to a C++ header of SPIR-V, at build time.
// runic_renderer_bake_shader (the Renderer's CMakeLists.txt) runs it; Bake/README.md describes it.
//
//   runic-shader-bake --name <name> --source <file.glsl> --output <file.hpp> --namespace <ns>
//                     [--depfile <file.d>] [--variant <A,B|NONE>]... [--include-dir <dir>]...

#include "Shaders/GlslCompiler.hpp"
#include "Shaders/ShaderStrings.hpp"
#include "Shaders/ShaderTemplate.hpp"

#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
namespace fs = std::filesystem;

constexpr int kExitSuccess = 0;
constexpr int kExitUsage = 2;
constexpr int kExitFailure = 1;

constexpr std::string_view kNameOption = "--name";
constexpr std::string_view kSourceOption = "--source";
constexpr std::string_view kOutputOption = "--output";
constexpr std::string_view kNamespaceOption = "--namespace";
constexpr std::string_view kDepfileOption = "--depfile";
constexpr std::string_view kVariantOption = "--variant";
constexpr std::string_view kIncludeDirOption = "--include-dir";
constexpr std::string_view kNoDefines = "NONE";
constexpr std::string_view kDefineSeparator = ",";
constexpr std::string_view kUsage =
    "usage: runic-shader-bake --name <name> --source <file.glsl> --output <file.hpp> "
    "--namespace <ns> [--depfile <file.d>] [--variant <A,B|NONE>]... [--include-dir <dir>]...";

constexpr std::size_t kWordsPerLine = 8;
constexpr int kWordHexDigits = 8;

struct Options {
    std::string name;
    fs::path source;
    fs::path output;
    std::string nameSpace;
    fs::path depfile;
    std::vector<std::string> variants;
    std::vector<fs::path> includeDirs;
};

std::optional<Options> ParseOptions(int argc, char **argv) {
    Options options;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string_view option = argv[i];
        const std::string value = argv[i + 1];
        if (option == kNameOption) {
            options.name = value;
        } else if (option == kSourceOption) {
            options.source = value;
        } else if (option == kOutputOption) {
            options.output = value;
        } else if (option == kNamespaceOption) {
            options.nameSpace = value;
        } else if (option == kDepfileOption) {
            options.depfile = value;
        } else if (option == kVariantOption) {
            options.variants.push_back(value == kNoDefines ? std::string() : value);
        } else if (option == kIncludeDirOption) {
            options.includeDirs.emplace_back(value);
        } else {
            return std::nullopt;
        }
    }
    if (argc % 2 == 0 || options.name.empty() || options.source.empty() ||
        options.output.empty() || options.nameSpace.empty()) {
        return std::nullopt;
    }
    if (options.variants.empty()) {
        options.variants.emplace_back();
    }
    return options;
}

std::optional<std::string> ReadFile(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return std::nullopt;
    }
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

// "blit" -> "Blit", "tone_map" -> "ToneMap": the symbol's name after its k.
std::string PascalCase(std::string_view name) {
    std::string pascal;
    bool upper = true;
    for (const char c : name) {
        if (!IsAsciiIdentifierChar(c) || c == '_') {
            upper = true;
            continue;
        }
        pascal += upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
        upper = false;
    }
    return pascal;
}

std::string_view StageEnumerator(ShaderStage stage) {
    switch (stage) {
    case ShaderStage::Vertex:
        return "Vertex";
    case ShaderStage::Fragment:
        return "Fragment";
    case ShaderStage::Compute:
        return "Compute";
    }
    return {};
}

std::string DefinesText(std::string_view variant) {
    std::string text;
    for (const std::string &define : Split(variant, kDefineSeparator)) {
        const std::string name = StripEdges(define);
        if (!name.empty()) {
            text += std::format("#define {}\n", name);
        }
    }
    return text;
}

// Make's depfile escaping: a space or a # is escaped with a backslash.
std::string DepfilePath(const fs::path &path) {
    std::string escaped;
    for (const char c : path.generic_string()) {
        if (c == ' ' || c == '#') {
            escaped += '\\';
        }
        escaped += c;
    }
    return escaped;
}

bool WriteFile(const fs::path &path, const std::string &text) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
    return static_cast<bool>(file);
}

} // namespace

int main(int argc, char **argv) {
    const std::optional<Options> options = ParseOptions(argc, argv);
    if (!options) {
        std::cerr << kUsage << '\n';
        return kExitUsage;
    }

    // Every file read, for the depfile: an edited include rebakes.
    std::set<fs::path> read;
    const fs::path sourcePath = fs::absolute(options->source).lexically_normal();
    const std::optional<std::string> sourceCode = ReadFile(sourcePath);
    if (!sourceCode) {
        std::cerr << std::format("{}: error: cannot read the file\n", sourcePath.generic_string());
        return kExitFailure;
    }
    read.insert(sourcePath);

    // An #include resolves beside the including file, then in each include directory.
    const ShaderIncludeLoader loader = [&](std::string_view path,
                                           std::string_view includer) -> std::optional<ShaderSource> {
        std::vector<fs::path> candidates{fs::path(includer).parent_path() / path};
        for (const fs::path &dir : options->includeDirs) {
            candidates.push_back(dir / path);
        }
        for (const fs::path &candidate : candidates) {
            const fs::path normal = fs::absolute(candidate).lexically_normal();
            if (std::optional<std::string> code = ReadFile(normal)) {
                read.insert(normal);
                return ShaderSource{normal.generic_string(), std::move(*code)};
            }
        }
        return std::nullopt;
    };

    ShaderTemplate shaderTemplate;
    ShaderDiagnostic diagnostic;
    if (ShaderTemplate::Parse({sourcePath.generic_string(), *sourceCode}, loader, shaderTemplate,
                              diagnostic) != ShaderStatus::Ok) {
        std::cerr << std::format("{}:{}: error: {}\n", diagnostic.file, diagnostic.line,
                                 diagnostic.message);
        return kExitFailure;
    }

    const std::string symbol = PascalCase(options->name);
    const std::string data = std::format("Baked{}Data", symbol);
    std::string header = std::format(
        "// Generated by runic-shader-bake from {}: do not edit.\n#pragma once\n\n"
        "#include \"BakedShader.hpp\"\n\n#include <cstdint>\n\nnamespace {} {{\n\nnamespace {} {{\n",
        sourcePath.filename().generic_string(), options->nameSpace, data);

    bool failed = false;
    std::string variantRows;
    for (std::size_t v = 0; v < options->variants.size(); v++) {
        const std::string &variant = options->variants[v];
        TemplateCode code;
        code.variantDefines = DefinesText(variant);
        std::string stageRows;
        for (const TemplateStageSource &stage : shaderTemplate.Build(code)) {
            const SpirvResult result =
                CompileGlsl(stage.stage, stage.glsl, shaderTemplate.SourceNames());
            if (!result.Succeeded()) {
                for (const ShaderDiagnostic &error : result.diagnostics) {
                    std::cerr << std::format("{}:{}: error: {} (variant \"{}\")\n",
                                             error.file.empty() ? sourcePath.generic_string()
                                                                : error.file,
                                             error.line, error.message, variant);
                }
                failed = true;
                continue;
            }
            const std::string array = std::format("kVariant{}{}", v, StageEnumerator(stage.stage));
            header += std::format("inline constexpr std::uint32_t {}[] = {{", array);
            for (std::size_t w = 0; w < result.spirv.size(); w++) {
                header += w % kWordsPerLine == 0 ? "\n    " : " ";
                header += std::format("0x{:0{}x},", result.spirv[w], kWordHexDigits);
            }
            header += "\n};\n";
            stageRows += std::format("    {{Runic::Renderer::ShaderStage::{}, {}}},\n",
                                     StageEnumerator(stage.stage), array);
        }
        header += std::format("inline constexpr Runic::Renderer::BakedStage kVariant{}Stages[] = {{\n{}}};\n\n",
                              v, stageRows);
        variantRows += std::format("    {{\"{}\", kVariant{}Stages}},\n", variant, v);
    }
    if (failed) {
        return kExitFailure;
    }
    header += std::format("inline constexpr Runic::Renderer::BakedVariant kVariants[] = {{\n{}}};\n\n"
                          "}} // namespace {}\n\n"
                          "inline constexpr Runic::Renderer::BakedShader k{}{{\"{}\", {}::kVariants}};\n\n"
                          "}} // namespace {}\n",
                          variantRows, data, symbol, options->name, data, options->nameSpace);

    if (!WriteFile(options->output, header)) {
        std::cerr << std::format("{}: error: cannot write the header\n",
                                 options->output.generic_string());
        return kExitFailure;
    }
    if (!options->depfile.empty()) {
        std::string depfile = DepfilePath(options->output) + ":";
        for (const fs::path &path : read) {
            depfile += " " + DepfilePath(path);
        }
        depfile += "\n";
        if (!WriteFile(options->depfile, depfile)) {
            std::cerr << std::format("{}: error: cannot write the depfile\n",
                                     options->depfile.generic_string());
            return kExitFailure;
        }
    }
    return kExitSuccess;
}
