# Renderer › Source/Scene

The scene renderer (REN-3), derived from Godot's `servers/rendering` (the origin of each file is in the module's
README). Read it in the order a frame runs:

| File | Holds |
| --- | --- |
| `SceneRenderer.cpp` | The public `SceneRenderer`: its handles (shaders, materials, instances, lights, render targets), parameter checks, and `Render`, which culls and then draws. Not derived. |
| `SceneCull.hpp`, `.cpp` | RendererSceneCull's part of a frame: the camera's projection, the frustum test of each instance, the material each surface draws with, a sun's orthogonal shadow camera and its casters. |
| `SceneShaderForwardClustered.hpp`, `.cpp` | The scene shader: Godot's template with its actions and defines, a material shader's two variants (depth and color), its render modes, and a pipeline per key (variant, cull, framebuffer format, vertex streams, specialization). A material's uniform buffer and texture set. |
| `RenderForwardClustered.hpp`, `.cpp` | RenderForwardClustered: the DFG lookup texture, the directional shadow atlas, the base uniform set, the render buffers per render target, the scene data and instances per pass, the shadow passes, the depth prepass, the opaque pass and the tonemapper. |
| `SceneMath.hpp` | The Godot math the files above share: Projection (perspective, orthogonal, depth correction, light bias, atlas rects, endpoints), how matrices are stored for the GPU, octahedral encoding, sRGB to linear, the Vogel disk. |

Filled by REN-3.
