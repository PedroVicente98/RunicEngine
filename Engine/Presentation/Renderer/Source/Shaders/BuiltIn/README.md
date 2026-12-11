# Source/Shaders/BuiltIn

The Renderer's built-in shaders: Godot 4.7.2's GLSL in its `.glsl` format (`#[vertex]` and `#[fragment]`, or
`#[compute]`, sections; `#VERSION_DEFINES` where a variant's defines go), each with Godot's MIT header and its line of
origin. The Renderer's `CMakeLists.txt` bakes every one with `runic_renderer_bake_shader` into
`RendererBuiltInShaders.hpp` (build tree), so they compile to SPIR-V at build time and a GLSL error fails the build.

| File | From Godot | Variants | Package |
| --- | --- | --- | --- |
| `blit.glsl` | `servers/rendering/renderer_rd/shaders/blit.glsl`, unchanged | NONE, USE_LAYER, USE_LAYER,APPLY_LENS_DISTORTION | REN-2 |

Later rungs add the shaders they use (the scene, effects and canvas shaders from REN-3 on).
