# Renderer › Source/Shaders

The shader code (REN-2), derived from Godot's `servers/rendering` (the shading language) and `renderer_rd`
(templates), with glslang and SPIRV-Reflect behind it. Namespace `Runic::Renderer::Detail`.

| File | Holds |
| --- | --- |
| `ShaderCommon.hpp` | What the shader code shares: shader modes, the status codes, a diagnostic (file, line, message), a source file and the include loader, the renderer constants Godot asks its servers for, the bug-report macros. |
| `ShaderStrings.hpp`, `.cpp` | The Godot String helpers the code calls, over `std::string`. |
| `Expression.hpp`, `.cpp` | Godot's `Expression` (REN-6 checkpoint 1, step 7, part 3): the parser into Godot's tree of nodes and its execution, with the rows of Godot's Variant operators for nil, booleans and integers (`ExpressionValue`); the tokenizer is the derived class's. |
| `ShaderExpression.hpp`, `.cpp` | Godot's `ShaderExpression`: the tokenizer of a `#if` or `#elif` condition (integers, `true` and `false`, identifiers, the operators), on `Expression`. |
| `ShaderPreprocessor.hpp`, `.cpp` | Godot's preprocessor: macros, conditions, includes (marked `@@>`/`@@<` for the parser's lines); the runtime's entry point, and in development builds the editor's (errors, disabled regions, completion). |
| `ShaderLanguage.hpp`, `.cpp` | Godot's parser: tokens, the syntax tree, types, constant folding, warnings; in development builds the editor's code completion and call hints. |
| `EditorLanguage.hpp` | Godot's `EditorLanguage` completion types (development builds): what the preprocessor's and the parser's completion return. |
| `ShaderTypes.hpp`, `.cpp` | The built-ins, render modes and stencil modes of every shader mode (a constant table). |
| `ShaderWarnings.hpp`, `.cpp` | Warning codes, names, messages and flags. |
| `ShaderCompiler.hpp`, `.cpp` | Godot's compiler: the syntax tree to GLSL, with a template's identifier actions; the global uniforms' types read from the material storage it is given (REN-6). |
| `ShaderTemplate.hpp`, `.cpp` | The half of Godot's ShaderRD a build runs without a device (REN-6): `glsl_builders.py`'s sections and includes (`BuildRdShaderCode`), the stage templates cut at their markers and the code a variant gets, with its `#line`s; the bake tool and `ShaderRd` share it. |
| `ShaderRd.hpp`, `.cpp` | Godot's `ShaderRD` whole (REN-6): a template's variants and groups, each version's shaders compiled as group tasks on the device's worker pool, placeholders for a group not enabled, the shader cache on disk in Godot's format, the native source code; `GeneratedShaderRd` stands for the classes Godot's build generates. |
| `PipelineHashMapRd.hpp` | Godot's `PipelineHashMapRD` whole (REN-6, step 6, part 1): a shader's pipelines by the hash of their key, each compiled once as a job on the device's worker pool (on the calling thread without one) or waited for, the compilations counted per source, the pipelines cleared when the specialization changes. |
| `GlslCompiler.hpp`, `.cpp` | GLSL to SPIR-V through glslang, errors with their file and line. |
| `ShaderIncludeDb.hpp`, `.cpp` | Godot's `ShaderIncludeDB` (REN-6): the built-in include files a shader's `#include` names, one registry per process. |
| `ShaderValue.cpp` | `ShaderValue` (Public/ShaderValue.hpp, REN-6): Godot's Variant where the storage and the shading language read it, its constructors, conversions and comparison. |
| `PropertyInfo.hpp` | Godot's `PropertyInfo` and its hints and usage flags (REN-6): what a shader's parameter list, a global uniform and an instance uniform describe themselves with. |
| `SceneShaderSources.hpp`, `.cpp` | Runic's: the loader of the embedded scene shader sources (`Scene/`), which the scene shader and the texture blit shader read their template and includes from. |
| `BakedShader.cpp` | `BakedShader::Find` and `Spec` (Public/BakedShader.hpp). |
| [`BuiltIn/`](BuiltIn/README.md) | The built-in GLSL, baked at build time. |
