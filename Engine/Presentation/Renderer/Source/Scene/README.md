# Renderer › Source/Scene

The scene renderer (REN-3) and its debug layer and view modes (REN-4), derived from Godot's `servers/rendering` (the origin of each file is in the module's
README). Read it in the order a frame runs:

| File | Holds |
| --- | --- |
| `SceneRenderer.cpp` | The public `SceneRenderer`: its handles (shaders, materials, instances, lights, render targets), parameter checks, the presenter (REN-5: shapes by RenderInstanceId straight into the instances, a material per color), the debug layer toggles and the view mode, and `Render`, which culls, adds the debug elements and then draws. Not derived. |
| `SceneCull.hpp`, `.cpp` | RendererSceneCull's part of a frame: the camera's projection, the frustum test of each instance, the material each surface draws with (opaque and alpha lists, each element's sorting depth), a sun's orthogonal shadow camera and its casters. |
| `CellOffsets.hpp`, `.cpp` | Camera-relative cells (REN-5): the offset of each render cell from the camera's 64-bit origin, worked out once per frame in 64 bits; cells out of reach have none. Runic's own. |
| `ShapeMeshes.hpp`, `.cpp` | The presenter's meshes (REN-5): a unit box, sphere and cylinder, a capsule per diameter and height, and a shape's transform inside its cell. Runic's own. |
| `DebugLayerRenderer.hpp`, `.cpp`, `DebugFont.c` | The debug layer (REN-4): Core's DebugGeometry in one vertex buffer per batch and primitive, refilled each frame; text as billboarded quads of font8x8's 8×8 glyphs (the C file compiles the font's table); cached debug meshes uploaded when the library's revision changes; the gizmo materials StandardMaterial3D writes. |
| `ScreenBlit.hpp`, `.cpp` | RendererCompositorRD's blit of a render target to a screen's draw list (REN-4). |
| `SceneShaderForwardClustered.hpp`, `.cpp` | The scene shader: Godot's template with its actions and defines, a material shader's two variants (depth and color), its render modes, and a pipeline per key (variant, cull, primitive, framebuffer format, vertex streams, transparent, wireframe, specialization); the default and overdraw materials. A material's uniform buffer and texture set. |
| `RenderForwardClustered.hpp`, `.cpp` | RenderForwardClustered: the DFG lookup texture, the directional shadow atlas, the base uniform set, the render buffers per render target, the scene data and instances per pass, the shadow passes, the depth prepass, the opaque pass, the alpha pass sorted back to front, the tonemapper; the view modes and Godot's render info. |
| `SceneMath.hpp` | The Godot math the files above share: Projection (perspective, orthogonal, depth correction, light bias, atlas rects, endpoints), how matrices are stored for the GPU, octahedral encoding, sRGB to linear, the Vogel disk. |

Filled by REN-3 and REN-4.
