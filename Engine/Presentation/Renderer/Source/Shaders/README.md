# Renderer › Source/Shaders

The shader code (REN-2), derived from Godot's `servers/rendering` (the shading language) and `renderer_rd`
(templates), with glslang and SPIRV-Reflect behind it. Namespace `Runic::Renderer::Detail`.

| File | Holds |
| --- | --- |
| `ShaderCommon.hpp` | What the shader code shares: shader modes, the status codes, a diagnostic (file, line, message), a source file and the include loader, the renderer constants Godot asks its servers for, the bug-report macros. |
| `ShaderStrings.hpp`, `.cpp` | The Godot String helpers the code calls, over `std::string`. |
| `ShaderExpression.hpp`, `.cpp` | The `#if` evaluator (64-bit integers, Godot Expression's priorities). |
| `ShaderPreprocessor.hpp`, `.cpp` | Godot's preprocessor: macros, conditions, includes (marked `@@>`/`@@<` for the parser's lines). |
| `ShaderLanguage.hpp`, `.cpp` | Godot's parser: tokens, the syntax tree, types, constant folding, warnings. |
| `ShaderTypes.hpp`, `.cpp` | The built-ins, render modes and stencil modes of every shader mode (a constant table). |
| `ShaderWarnings.hpp`, `.cpp` | Warning codes, names, messages and flags. |
| `ShaderCompiler.hpp`, `.cpp` | Godot's compiler: the syntax tree to GLSL, with a template's identifier actions. |
| `ShaderTemplate.hpp`, `.cpp` | GLSL templates in Godot's `.glsl` format: sections, includes, markers, variants, `#line`s. |
| `GlslCompiler.hpp`, `.cpp` | GLSL to SPIR-V through glslang, errors with their file and line. |
| `ShaderIncludeDb.hpp`, `.cpp` | Godot's `ShaderIncludeDB` (REN-6): the built-in include files a shader's `#include` names, one registry per process. |
| `MaterialShader.hpp`, `.cpp` | A material compiled at run time: preprocess, parse and translate, fill a template, compile. |
| `BakedShader.cpp` | `BakedShader::Find` and `Spec` (Public/BakedShader.hpp). |
| [`BuiltIn/`](BuiltIn/README.md) | The built-in GLSL, baked at build time. |
