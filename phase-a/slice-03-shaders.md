# Slice 3 · Shaders

Package: REN-2 ([#205](https://github.com/PedroVicente98/RunicEngine/issues/205)). Slice issue
[#317](https://github.com/PedroVicente98/RunicEngine/issues/317). Done on 11 December 2026, on `phase/a`: contract
`d2f36e2`, code ``4169a24``.

## What was built

- **Shaders compile at build time.** `runic_renderer_bake_shader(<target> NAME SOURCE HEADER NAMESPACE [VARIANTS]
  [INCLUDE_DIRS])` runs the bake tool `runic-shader-bake` on a GLSL file in Godot's `.glsl` format
  (`#[vertex]`/`#[fragment]` or `#[compute]` sections, `#VERSION_DEFINES` for a variant's defines, `#include`).
  - The tool writes a header with one `BakedShader`: SPIR-V for each variant and stage, in read-only data.
  - It also writes a depfile, so editing an included file rebakes the shader.
  - A GLSL error fails the build and prints `file:line: error: …`, with the file and line inside an include.
  - Three users bake today:
    - the Renderer, its first built-in shader (Godot's `blit.glsl` with three variants);
    - the tests, the REN-1 triangle and compute shader;
    - RunicClient, its triangle. `ClientShaders.hpp` and `Tests/TestShaders.hpp` (hand-pasted SPIR-V) are gone.
- **A shader's layout is read from its SPIR-V.** `CreateShader` takes only the stages. SPIRV-Reflect reads the
  uniform sets and the push constant size: stages are merged, readonly storage is marked, and two stages that disagree
  fail. `GetShaderLayout` returns the layout.
  - Layouts may name samplers, textures and arrays. Uniform sets of those arrive with REN-3.
- **Material shaders compile at run time.** `CompileMaterialShader` follows Godot's material path:
  1. The preprocessor: macros, `#if` conditions, and includes through a loader the caller gives.
  2. The parser, with each shader mode's built-ins, constant folding and warnings.
  3. The compiler, which writes GLSL using a template's identifier actions.
  4. The template's markers receive the code, and glslang compiles the result.
  - A material that does not parse reports its file and line. When the error is in an `#include`d file, that file
    is named.
  - The test template draws a material whose uniform is set from a buffer, and the pixel is read back.
- **The pipeline cache.**
  - `RenderDeviceSpec::pipelineCachePath` names the file. It is loaded when its header (Godot's: size, hash, vendor,
    device, driver version, the cache UUID, ABI) matches this GPU and driver. Otherwise it is ignored with a log line.
  - It is saved by `SavePipelineCache()` and when the device is destroyed. The write goes to a `.partial` file that
    is then renamed.
  - Every pipeline is created through the cache.

## How the code is organized

| Where | What |
| --- | --- |
| `Renderer/Public/BakedShader.hpp` | What a baked header defines; `Find` and `Spec` per variant |
| `Renderer/Public/RenderDeviceTypes.hpp`, `RenderDevice.hpp` | `ShaderLayout`, the sampler types, `GetShaderLayout`, the pipeline cache |
| `Renderer/Source/Shaders/ShaderPreprocessor`, `ShaderExpression` | Godot's preprocessor; the `#if` evaluator |
| `Renderer/Source/Shaders/ShaderLanguage`, `ShaderTypes`, `ShaderWarnings` | Godot's parser, its built-ins per mode, its warnings |
| `Renderer/Source/Shaders/ShaderCompiler` | Godot's shading language to GLSL |
| `Renderer/Source/Shaders/ShaderTemplate` | Godot's `.glsl` format (glsl_builders.py and ShaderRD in one) |
| `Renderer/Source/Shaders/GlslCompiler`, `ShaderReflection` | glslang and SPIRV-Reflect |
| `Renderer/Source/Shaders/MaterialShader` | The run-time material path |
| `Renderer/Source/Shaders/BuiltIn/blit.glsl` | Godot's blit shader, unchanged |
| `Renderer/Bake/Main.cpp`, `Renderer/CMakeLists.txt` | The bake tool and `runic_renderer_bake_shader` |
| `Renderer/Source/Drivers/Vulkan/VulkanDriver.cpp` | Layouts from reflection, sampler descriptor types, the pipeline cache |
| `Renderer/Tests/` | 37 new tests; `Tests/Shaders/` holds the GLSL they bake and the material template |
| `Programs/RunicClient/Shaders/triangle.glsl` | The client's triangle, baked |

## How to read it

1. `Renderer/ARCHITECTURE.md` (the REN-2 paragraphs and the list of changes from Godot).
2. `Tests/MaterialShaderTests.cpp` (`DrawsWithItsUniforms`), then `Source/Shaders/MaterialShader.cpp`: the whole run-time
   path on one page.
3. `Source/Shaders/ShaderTemplate.cpp`: how a template is cut into chunks, and where the `#line` directives come from.
4. `Bake/Main.cpp` and the bake function in `Renderer/CMakeLists.txt`; the generated header is in
   `build/debug/Engine/Presentation/Renderer/BakedShaders/runic_renderer/RendererBuiltInShaders.hpp`.
5. `Source/Shaders/ShaderLanguage.cpp` is Godot's parser, about 12,000 lines. Read it by feature, starting from
   `Compile` and `ParseShader`.

## How to run it

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug   # 576 tests
RUNIC_TEST_REQUIRE_GPU=1 RUNIC_TEST_REQUIRE_VALIDATION=1 ./build/debug/bin/RunicRendererTests --gtest_filter='*Shader*:PipelineCache.*'
./build/debug/bin/runic-shader-bake --name example --source Engine/Presentation/Renderer/Tests/Shaders/Broken/broken.glsl \
    --output /tmp/example.hpp --namespace Example   # prints broken.glsl:6: error: …
./build/debug/bin/RunicClient                         # the same triangle, now from baked GLSL
```

## Decisions taken in the slice

1. **Reflection replaces caller-given layouts.** `ShaderSpec` lost `uniformSets` and `pushConstantBytes`, which REN-1
   had marked as temporary. The device checks a uniform set against the reflected layout.
2. **Material compiling stays private (`Detail`).** Nothing outside the Renderer compiles materials before REN-3's
   scene renderer brings the real templates and identifier actions, so there is no public API for it yet. The tests
   reach it through `Source/`.
3. **The bake tool compiles three of the module's sources itself** (`GlslCompiler`, `ShaderTemplate`,
   `ShaderStrings`) with Core and glslang. It needs no Vulkan or window, and builds before the Renderer it bakes for.
   It lives in `Renderer/Bake/`, outside the globbed `Source/`.
4. **Built-in shaders are Godot's, unchanged.** `blit.glsl` is copied as is, with Godot's header and an origin line
   saying "unchanged". Templates accept comments (line or block) before the first section, so the header can stay.
5. **`#line` directives.** glslang is told where every line came from. A `#line L S` (S being the index in
   `SourceNames`) is emitted after `#version` wherever the text stops being consecutive: after a marker or an include.
   Limit: a `#line` inside an inactive `#if` block is skipped by glslang, so lines after such a block can be off.
   No template does that today.
6. **Changes from Godot, each one listed in ARCHITECTURE.md:**
   - `#if` evaluates 64-bit integers with Godot Expression's priorities. Godot's tokenizer dropped `^` and `~`;
     here they work.
   - The `mat4 * vec4` constant fold read the wrong operand in Godot; fixed here.
   - The set of built-in functions is built once and thread-safe. Godot counts parser instances.
   - The renderer's queries are constants: Forward+, no low-end path, no XR, 31 varyings.
   - Errors are returned as file, line and message instead of printed.
   - No code completion and no global shader uniforms (both belong to the editor and to the material storage).
7. **A material's mode must match its code.** Godot picks the mode from `shader_type`. Here the caller names the
   template's mode, and a mismatch is an error on line 1.
8. **The pipeline cache hash is FNV-1a 64** (the module's `Hash64`) where Godot uses murmur3. The file is only ever
   read by the build that wrote it, so the choice is local.

## Verification

- debug, ci-gcc and ci-clang (warnings as errors): 576 tests. headless: 463. asan and tsan: 417 each. The Renderer
  is presentation, so it is not in the headless presets.
- The Renderer's GPU tests (59, 37 of them new) with validation and synchronization validation clean on Intel RPL-S
  (Mesa), NVIDIA RTX 3050 and lavapipe.
- The bake runs in every build: the built-in blit (3 variants), the test triangle (2), the compute shader and the
  client's triangle. `renderer.shader_bake_reports_errors` and `renderer.shader_bake_names_the_line` pin a failing
  bake.
- Not checked: RunicClient by hand on a display (its offscreen check, `programs.runic_client_draws`, passes).

## Open items for the owner

- **Named values and Godot's tables (a question).** The derived parser keeps Godot's tables of built-ins, keywords,
  render modes and their GLSL names as literal rows: `{"ALBEDO", TYPE_VEC3}`, `"render_mode unshaded"` and so on.
  Turning each of those thousands of strings into a named constant would make the tables unreadable, and they are
  data, not values with one meaning. The ARCHITECTURE.md records this reading. Please confirm it, or say how the rule
  should apply to them.
- **Look at the triangle:** `./build/debug/bin/RunicClient`. It should look exactly as in slice 2, since only its
  shaders' origin changed.
- glslang and SPIRV-Reflect joined the pinned third parties (Vulkan SDK 1.4.363.0, each with its SHA-256).

## Hours

About 5 hours:

| Work | Time |
| --- | --- |
| Godot's shader sources read; the port of the language, preprocessor and compiler | 2.2 h |
| Contract: headers, tests, recipes, the bake function | 1.0 h |
| Templates, glslang, reflection, materials, the bake tool, the device and driver | 1.2 h |
| Preset runs, fixes, docs and this note | 0.6 h |
