# Renderer › Bake

`runic-shader-bake` (target `runic_shader_bake`), the build-time half of REN-2: `runic_renderer_bake_shader` (the
module's `CMakeLists.txt`) runs it when a target that bakes a shader builds. It does what Godot does in
`glsl_builders.py` and in ShaderRD at startup, ahead of time:

1. reads a GLSL file in Godot's format and its `#include`s (beside the including file, then in the `--include-dir`s)
   as `glsl_builders.py` does (`BuildRdShaderCode`): vertex and fragment, compute, or ray tracing sections;
2. builds each variant's stages as ShaderRD does (`ShaderTemplate`: the variant's macros and the driver's
   `RENDER_DRIVER_VULKAN` at `#VERSION_DEFINES`) and compiles them with glslang (`GlslCompiler`);
3. writes a header that defines `inline constexpr Runic::Renderer::BakedShader k<Name>` (SPIR-V words per variant
   and stage), and a depfile naming every file read, so an edited include rebakes.

A GLSL error prints `file:line: error: message` for each error and exits non-zero, which fails the build.

```sh
runic-shader-bake --name blit --source blit.glsl --output RendererBuiltInShaders.hpp \
    --namespace Runic::Renderer::Detail --depfile RendererBuiltInShaders.hpp.d \
    --variant NONE --variant USE_LAYER --variant USE_LAYER,APPLY_LENS_DISTORTION
```

It compiles the module's shader sources itself (`Source/Shaders/GlslCompiler.cpp`, `ShaderTemplate.cpp`,
`ShaderIncludeDb.cpp`, `ShaderStrings.cpp`) with Core and glslang: no window, device or Vulkan. Filled by REN-2; REN-6
(checkpoint 1, step 4) moved it onto Godot's ShaderRD split.

`EmbedSources.cmake` (REN-3) is the build-time half of `runic_renderer_embed_sources`: run as `cmake -P`, it writes a
header holding text files as byte arrays with their paths, so the scene shader's GLSL (`Source/Shaders/Scene/`) is in
the program and the renderer compiles it with each material at run time, as Godot keeps its `.glsl` files as strings.

`MakeLtcLut.cmake` (REN-6, checkpoint 1, step 6, part 4) does what Godot's `servers/rendering/storage/make_ltc_lut.py`
does: run as `cmake -P` by the module's `CMakeLists.txt`, it reads Godot's two LTC tables (`Source/Storage/Ltc/`, each
a 148-byte DDS header and 64 x 64 RGBA 32-bit floats) and writes `RendererLtcLut.hpp` (build tree) with
`kLtcLutDimensions` and the two tables' bytes, as `ltc_lut.gen.h` holds them.
