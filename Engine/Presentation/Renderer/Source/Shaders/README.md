# Renderer › Source/Shaders

The shader code (REN-2), derived from Godot's `servers/rendering` (the shading language) and `renderer_rd`
(templates), with glslang and SPIRV-Reflect behind it. Namespace `Runic::Renderer::Detail`.

| File | Holds |
| --- | --- |
| `ShaderCommon.hpp` | What the shader code shares: shader modes, the status codes, a diagnostic (file, line, message), a source file and the include loader, the renderer constants Godot asks its servers for, the bug-report macros. |
| `ShaderStrings.hpp`, `.cpp` | The Godot String helpers the code calls, over `std::string`. |
| `ShaderExpression.hpp`, `.cpp` | The `#if` evaluator (64-bit integers, Godot Expression's priorities). |
| `ShaderPreprocessor.hpp`, `.cpp` | Godot's preprocessor: macros, conditions, includes (marked `@@>`/`@@<` for the parser's lines); the runtime's entry point, and in development builds the editor's (errors, disabled regions, completion). |
| `ShaderLanguage.hpp`, `.cpp` | Godot's parser: tokens, the syntax tree, types, constant folding, warnings; in development builds the editor's code completion and call hints. |
| `EditorLanguage.hpp` | Godot's `EditorLanguage` completion types (development builds): what the preprocessor's and the parser's completion return. |
| `ShaderTypes.hpp`, `.cpp` | The built-ins, render modes and stencil modes of every shader mode (a constant table). |
| `ShaderWarnings.hpp`, `.cpp` | Warning codes, names, messages and flags. |
| `ShaderCompiler.hpp`, `.cpp` | Godot's compiler: the syntax tree to GLSL, with a template's identifier actions. |
| `ShaderTemplate.hpp`, `.cpp` | The half of Godot's ShaderRD a build runs without a device (REN-6): `glsl_builders.py`'s sections and includes (`BuildRdShaderCode`), the stage templates cut at their markers and the code a variant gets, with its `#line`s; the bake tool and `ShaderRd` share it. |
| `ShaderRd.hpp`, `.cpp` | Godot's `ShaderRD` whole (REN-6): a template's variants and groups, each version's shaders compiled as group tasks on the device's worker pool, placeholders for a group not enabled, the shader cache on disk in Godot's format, the native source code; `GeneratedShaderRd` stands for the classes Godot's build generates. |
| `GlslCompiler.hpp`, `.cpp` | GLSL to SPIR-V through glslang, errors with their file and line. |
| `ShaderIncludeDb.hpp`, `.cpp` | Godot's `ShaderIncludeDB` (REN-6): the built-in include files a shader's `#include` names, one registry per process. |
| `MaterialShader.hpp`, `.cpp` | A material translated at run time: preprocess, parse and translate (the front half of Godot's `ShaderData::set_code`; `ShaderRd` compiles the result). |
| `BakedShader.cpp` | `BakedShader::Find` and `Spec` (Public/BakedShader.hpp). |
| [`BuiltIn/`](BuiltIn/README.md) | The built-in GLSL, baked at build time. |
