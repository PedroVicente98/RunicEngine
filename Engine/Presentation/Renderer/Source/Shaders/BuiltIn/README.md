# Source/Shaders/BuiltIn

The Renderer's built-in shaders: Godot 4.7.2's GLSL in its `.glsl` format (`#[vertex]` and `#[fragment]`, or
`#[compute]`, sections; `#VERSION_DEFINES` where a variant's defines go), each with Godot's MIT header and its line of
origin. The Renderer's `CMakeLists.txt` bakes every one with `runic_renderer_bake_shader` into
`RendererBuiltInShaders.hpp` (build tree), so they compile to SPIR-V at build time and a GLSL error fails the build.

| File | From Godot | Variants | Package |
| --- | --- | --- | --- |
| `blit.glsl` | `servers/rendering/renderer_rd/shaders/blit.glsl`, unchanged | NONE, USE_LAYER, USE_LAYER,APPLY_LENS_DISTORTION | REN-2 |
| `tonemap.glsl` | `servers/rendering/renderer_rd/shaders/effects/tonemap.glsl`, unchanged (into `RendererTonemapShaders.hpp`) | NONE (the scene renderer's tonemapper, no multiview or subpass) | REN-3 |
| `integrate_dfg.glsl` | `servers/rendering/renderer_rd/shaders/forward_clustered/integrate_dfg.glsl`, unchanged (into `RendererDfgShaders.hpp`) | NONE | REN-3 |

The scene shader is not baked: it compiles with each material at run time (`../Scene/`). Later rungs add the shaders
they use (effects and canvas shaders).
