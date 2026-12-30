# Third-party notices

RunicEngine is MIT-licensed. It contains code derived from the Godot Engine and links the libraries below. Each
derived file keeps Godot's full header and a line naming its origin (RunicDocs › Godot-derived code › Credit and
license); each module's README lists its derived files in an Origin table. What ships carries these notices (a
licenses file next to every executable, the editor's Help › About), added with the first shipped program.

## Godot Engine 4.8-stable (6b1d992)

Source: https://github.com/godotengine/godot. The base since Phase B (slice 14a); Phase A's code came from
4.7.2-stable (ed1daf0b) and was brought to 4.8 by MATH-2, REN-14 and IMP-3. Parts used so far (each module's README
lists its files in its Origin table):

- `core/math` (aabb, plane, projection, rect2, basis, vector3, transform_3d, geometry_3d, math_funcs) in Runic::Math
  and the Renderer's scene math; `core/math` (transform_interpolator, dynamic_bvh, Bullet's below) and
  `core/templates` (bin_sorted_array, sort_array, self_list) in the Renderer;
- `core/templates` (rid, rid_owner, paged_allocator, hashfuncs), `core/os` (spin_lock), `core/crypto` (crypto_core),
  `core/string` (ustring's hash texts), `thirdparty/mbedtls/godot` (the Mbed TLS configuration and platform functions),
  the platforms' get_entropy (`platform/linuxbsd`, `platform/windows`, `platform/macos`) and `core/io` (image, in the
  Importer until REN-6) in Runic::Core;
- `servers/rendering` (rendering_device, rendering_device_graph, rendering_device_driver, rendering_device_commons,
  shader_language, shader_preprocessor, shader_compiler, shader_types, shader_warnings, rendering_shader_container,
  shader_include_db, rendering_server_types, rendering_server_enums, renderer_scene_cull,
  renderer_scene_occlusion_cull, storage's utilities), `glsl_builders.py` (the part of Godot's build that reads its
  `.glsl` files), `servers/rendering/renderer_rd` (shader_rd, renderer_compositor_rd, the forward_clustered renderer
  and scene shader, the framebuffer, pipeline and uniform set caches, storage_rd's texture, material, mesh, light and
  render-scene-data storage and forward ids, effects), their shaders (`renderer_rd/shaders`: the scene shader and its
  includes, blit, tonemap, integrate_dfg), `drivers/vulkan` (rendering_context_driver_vulkan,
  rendering_device_driver_vulkan), `modules/glslang`, `scene/resources` (material), `core/string` (ustring's number
  printing), `core/object` (editor_language's completion types), the image decompressors of `modules/bcdec`,
  `modules/etcpak` and `modules/astcenc` and the occlusion culling of `modules/raycast` (raycast_occlusion_cull) in
  Runic::Renderer;
- `drivers/png` (png_driver_common), `modules/jpg` (image_loader_libjpeg_turbo), `modules/etcpak`, `modules/cvtt` and
  `modules/astcenc` (the compressors' calls), `editor/import/3d` (resource_importer_scene's
  naming suffixes and mesh steps), `scene/resources/3d` (importer_mesh), `modules/gltf` (gltf_document's unused-vertex
  removal) and `servers/rendering` (rendering_server's LOD storage rules) in Runic::Importer.

The COPYRIGHT.txt entry for them:

```
Files: *
Comment: Godot Engine
Copyright: 2014-present, Godot Engine contributors
 2007-2014, Juan Linietsky, Ariel Manzur
License: Expat
```

Godot's license (LICENSE.txt):

```
Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md).
Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

"Godot" and its logo are trademarks of the Godot Foundation; RunicEngine only states that it contains code derived
from the Godot Engine.

## Bullet's dynamic BVH (in Godot's `core/math/dynamic_bvh`)

Godot's DynamicBVH, which the Renderer's scene culling derives from (`Source/Scene/DynamicBvh.hpp`, `.cpp`, REN-6
checkpoint 2), is based on Bullet's Dbvh (the DynamicBVH implementation by Nathanael Presson). Its header carries
Bullet's notice, which the derived header keeps as Godot has it:

```
Bullet Continuous Collision Detection and Physics Library
Copyright (c) 2003-2013 Erwin Coumans  http://bulletphysics.org

This software is provided 'as-is', without any express or implied warranty.
In no event will the authors be held liable for any damages arising from the use of this software.
Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it freely,
subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not claim that you wrote the original software. If you use this software in a product, an acknowledgment in the product documentation would be appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not be misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
```

## Libraries

Downloaded on configure at pinned versions (cmake/Dependencies.cmake, cmake/RunicTesting.cmake); each archive in
`external/` carries its full license text. Godot's etcpak block decoders come as two pinned files (no license file of
their own: etcpak's LICENSE.txt, in `external/etcpak-2.1/`, covers them).

| Library | Version | License | Used by |
| --- | --- | --- | --- |
| GLM | 1.0.3 | MIT (the Happy Bunny License is the alternative) | Runic::Math |
| Flecs | 4.2.0 | MIT | Runic::ECS |
| yyjson | 0.12.0 | MIT | Runic::Core (the settings files' JSON, CORE-8) |
| Mbed TLS (with TF-PSA-Crypto) | 4.1.2 | Apache-2.0 (GPL-2.0-or-later is the alternative) | Runic::Core (Godot's CryptoCore: the hashes that name the shader cache's files, AES, random bytes, base64; REN-6) |
| Jolt Physics | 5.6.0 | MIT | Runic::Physics |
| SDL | 3.4.22 | zlib | Runic::Window |
| Vulkan-Headers | 1.4.363 (Vulkan SDK 1.4.363.0) | Apache-2.0 OR MIT | Runic::Renderer |
| volk | Vulkan SDK 1.4.363.0 | MIT | Runic::Renderer |
| Vulkan Memory Allocator | 3.5.0 | MIT | Runic::Renderer |
| glslang | Vulkan SDK 1.4.363.0 | BSD-3-Clause, BSD-2-Clause, MIT, Apache-2.0 and the Bison exception to GPL-3.0 for its generated parser (its LICENSE.txt) | Runic::Renderer, and the Renderer's build-time shader bake tool |
| SPIRV-Reflect | Vulkan SDK 1.4.363.0 | Apache-2.0 | Runic::Renderer |
| font8x8 | 8e279d2 (2017) | Public domain | Runic::Renderer (the debug text's glyphs, REN-4) |
| bcdec | 80859ed (2026, version 0.985: Godot 4.8's) | MIT (the Unlicense is the alternative) | Runic::Renderer (Godot's BC and BPTC decompressor, REN-6) |
| etcpak | 2.1 | BSD-3-Clause | Runic::Renderer (its tables, under Godot's ETC decoders, REN-6) and Runic::Importer (the S3TC, ETC and ETC2 compressor, IMP-1) |
| Godot's etcpak block decoders (`thirdparty/etcpak/DecodeRGB.cpp`, `.hpp` of Godot 4.8-stable, 6b1d992) | 6b1d992 | BSD-3-Clause (etcpak's; "based on the code from the original repository") | Runic::Renderer (Godot's ETC1, ETC2 and EAC decompressor, REN-6) |
| astc-encoder | 5.7.1 | Apache-2.0 | Runic::Renderer (Godot's ASTC decompressor, REN-6) and Runic::Importer (the ASTC compressor, IMP-1) |
| Embree | 4.4.0 (ff93817: Godot 4.8's) | Apache-2.0 | Runic::Renderer (the occlusion culling's ray caster, Godot's raycast module, REN-6) |
| Vulkan-Utility-Libraries | Vulkan SDK 1.4.363.0 | Apache-2.0 | Runic::Renderer (`vk_enum_string_helper.h`, REN-6) |
| zstd | 1.5.7 | BSD-3-Clause (GPL-2.0 is the alternative) | Runic::Renderer (the shader container's compression, REN-6) |
| smol-v | 9dd54c3 | MIT | Runic::Renderer (SPIR-V compression in the shader container, REN-6) |
| re-spirv | 29a77fc | MIT | Runic::Renderer (SPIR-V specialization before the driver's, REN-6) |
| Dear ImGui | 1.93.1-docking | MIT | Runic::DevOverlay (DEV-1), development builds only, and Runic::EditorUI (EDT-1, with its SDL3 backend): never shipped |
| Lucide | 1.94.0 (the font release) | ISC | Runic::EditorUI's icon font (EDT-1): never shipped |
| Inter | 4.1 | SIL OFL 1.1 | Runic::EditorUI's text font, Regular and SemiBold (EDT-1, 18 December 2026): never shipped |
| JetBrains Mono | 2.304 | SIL OFL 1.1 | Runic::EditorUI's monospace font (EDT-1, 18 December 2026): never shipped |
| Tracy | 0.15.0 | BSD-3-Clause | Runic::Core's CPU timeline (DEV-4), development builds only: never shipped |
| GoogleTest | 1.17.0 | BSD-3-Clause | tests only, never shipped |
