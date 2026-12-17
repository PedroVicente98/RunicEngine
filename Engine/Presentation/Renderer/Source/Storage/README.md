# Renderer › Source/Storage

Godot's storage on the device (REN-3), derived from `servers/rendering/renderer_rd/storage_rd/` (the origin of each
file is in the module's README). The scene renderer keeps one of each.

| File | Holds |
| --- | --- |
| `TextureStorage.hpp`, `.cpp` | Godot's default textures (white, black, normal, depth, arrays, 3D), RGBA8 textures with their sRGB view, render targets (an RGBA8 color texture and its framebuffer). |
| `MaterialStorage.hpp`, `.cpp` | The default samplers (every filter, clamped and repeating), the global shader uniforms' buffer, and a material's uniform data: its std140 buffer and its textures, with Godot's hints and defaults. |
| `MeshStorage.hpp`, `.cpp` | Meshes: surfaces packed as Godot packs them (positions, octahedral normals and tangents, uvs, 16- or 32-bit indices), their bounds and the vertex layout each surface gives. |

Filled by REN-3.
