# Renderer › Source/Storage

Godot's storage on the device (REN-3), derived from `servers/rendering/renderer_rd/storage_rd/` (the origin of each
file is in the module's README). The scene renderer keeps one of each.

| File | Holds |
| --- | --- |
| `TextureStorage.hpp`, `.cpp` | Godot's default textures (white, black, normal, depth, arrays, 3D), RGBA8 textures with their sRGB view, render targets (an RGBA8 color texture and its framebuffer). |
| `MaterialStorage.hpp`, `.cpp` | The default samplers (every filter, clamped and repeating), the global shader uniforms' buffer, and a material's uniform data: its std140 buffer and its textures, with Godot's hints and defaults. |
| `UniformSetCacheRd.hpp`, `.cpp` | Godot's `UniformSetCacheRD` whole (REN-6): uniform sets keyed by shader, set and uniforms, made on first request and dropped when the device frees what they use. |
| `HandlePool.hpp` | Phase A's handle pool for the storage's and the scene renderer's own records (textures, materials, meshes, instances); it moved here from the device in REN-6 step 3 and goes when steps 5 and 6 port Godot's storage and scene renderer, whose RID owners replace it. |
| `MeshStorage.hpp`, `.cpp` | Meshes: surfaces packed as Godot packs them (positions, octahedral normals and tangents, uvs, 16- or 32-bit indices), their bounds and the vertex layout each surface gives. |

Filled by REN-3; REN-6 (checkpoint 1, step 3) adds the uniform set cache and moves the handle pool here.
