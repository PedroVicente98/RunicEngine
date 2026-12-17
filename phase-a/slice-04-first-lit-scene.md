# Slice 4 · First lit scene

Package: REN-3 ([#206](https://github.com/PedroVicente98/RunicEngine/issues/206)). Slice issue
[#318](https://github.com/PedroVicente98/RunicEngine/issues/318). Done on 17 December 2026, on `phase/a`: contract
`68a0f02`, code `5e2a02d`.

## What was built

- **A scene renderer that draws what Godot draws.** `SceneRenderer::Create(device)` gives the API of the contract:
  - material shaders in Godot's shading language and materials with checked parameters;
  - RGBA8 textures, meshes from Godot's arrays with their bounds;
  - instances, a directional light with an orthogonal shadow, the environment (background, ambient, linear tonemapper);
  - render targets, `Render(target, camera)` and the frame's stats (visible and culled instances, shadow casters,
    draw calls).
- **Godot's own scene shader.** `scene_forward_clustered.glsl` and its includes are copied unchanged and embedded in
  the program as text. Each material compiles into the template at run time, in a depth variant and a color variant,
  with Godot's identifier actions, render-mode defines and specialization constants.
- **Godot's Forward+ frame, in its order:**
  1. the DFG lookup texture, computed once (`integrate_dfg.glsl`, baked);
  2. for each shadowed sun: its shadow camera (RendererSceneCull's setup), its casters, a depth pass into the 4096²
     directional shadow atlas;
  3. the depth prepass, then the opaque pass over the background color, into an RGBA16F color and a 32-bit depth;
  4. the tonemapper (`tonemap.glsl`, baked) into the RGBA8 render target, with the sRGB conversion.
- **Storage** (`Source/Storage/`): Godot's default textures and samplers, textures with an sRGB view, render targets,
  materials' std140 uniform buffers and texture sets with Godot's hints, meshes packed as Godot packs them (octahedral
  normals and tangents, 16-bit indices when they fit).
- **Device additions** the scene needs: texture types and views, samplers with compare, uniform arrays, indexed and
  multi-buffer draws, depth attachments, pipeline states, specialization constants (contract commit); and in the code
  commit, vertex input reflection and Godot's rule that a uniform set binds to any shader with the same set layout.

## How the code is organized

| Where | What |
| --- | --- |
| `Renderer/Public/SceneRenderer.hpp`, `SceneTypes.hpp` | The API: handles, specs, the camera, stats |
| `Renderer/Source/Scene/SceneRenderer.cpp` | The handles and `Render` (cull, then draw) |
| `Renderer/Source/Scene/SceneCull` | The view's frustum test, the materials, the sun's shadow camera and its casters |
| `Renderer/Source/Scene/SceneShaderForwardClustered` | The scene shader: actions, variants, render modes, pipelines, material data |
| `Renderer/Source/Scene/RenderForwardClustered` | The GPU structures, uniform sets, passes and the tonemapper |
| `Renderer/Source/Scene/SceneMath.hpp` | Godot's Projection math, matrix storage, octahedral encoding, sRGB |
| `Renderer/Source/Storage/` | Texture, material and mesh storage |
| `Renderer/Source/Shaders/Scene/` | Godot's scene GLSL, unchanged, embedded by `Bake/EmbedSources.cmake` |
| `Renderer/Source/Shaders/BuiltIn/tonemap.glsl`, `integrate_dfg.glsl` | Godot's, unchanged, baked |
| `Renderer/Source/Device/HandlePool.hpp` | The handle pool, shared by the device and the scene renderer |
| `Renderer/Tests/SceneRendererTests.cpp` | The reference match and the API tests |
| `Renderer/Tests/References/first_lit_scene/` | The Godot project, its image, raw pixels and `scene.txt` |

## How to read it

1. `Renderer/ARCHITECTURE.md`: the REN-3 paragraphs and the list "Changes in the storage and the scene renderer".
2. `Tests/SceneRendererTests.cpp` (`MatchesGodotsImageOfTheFirstLitScene`): how the scene is built from `scene.txt`.
3. `Source/Scene/SceneRenderer.cpp`, then `SceneCull.cpp`.
4. `Source/Scene/RenderForwardClustered.cpp`, from `Render` at the bottom upwards: the passes, then `PreparePass`
   (Godot's `update_ubo`, instance data and render-pass set), then `Initialize`.
5. `Source/Scene/SceneShaderForwardClustered.cpp`: how a material becomes two variants and its pipelines.

## How to run it

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug   # 587 tests
RUNIC_TEST_REQUIRE_GPU=1 RUNIC_TEST_REQUIRE_VALIDATION=1 ./build/debug/bin/RunicRendererTests --gtest_filter='SceneRenderer.*'
# a failed match writes first_lit_scene_runic.ppm in the working folder
```

To render Godot's reference again: `Tests/References/README.md` (the official Godot 4.7.2 binary on lavapipe under
Xvfb).

## Decisions taken in the slice

1. **The reference is Godot's own image** (the owner's choice: closest result). The official Godot 4.7.2 binary
   renders the scene on lavapipe; `scene.txt` carries every number, so the Runic test builds the same scene.
   Tolerance: 99% of the pixels within 8/255 per channel (the owner, 2026-12-11). Result: 99.997% on Intel and
   NVIDIA, 100% on lavapipe; the 7 to 8 pixels off are single pixels on the checker squares' borders, where the nearest-filtered
   texture picks the neighbouring square by a rounding difference.
2. **The scene shader is compiled at run time, not baked**, as in Godot: a material's code goes into the template.
   The GLSL is embedded as text, so the program needs no files beside it.
3. **Storage in `Source/Storage/`, the scene in `Source/Scene/`**, as the module's folder plan names them.
4. **Stage A fixes Godot's settings at their defaults** (roughness limiter, shadow filter qualities, Light3D's fade,
   opacity and range) as named constants, and leaves out what the scene does not use: the light culler pass,
   instancing of equal elements, transparent materials, the stencil, the parallel-split shadows, omni and spot lights.
   Each is listed in ARCHITECTURE.md.
5. **The depth is `D32Sfloat`** where Godot uses `D32_SFLOAT_S8_UINT`; nothing in Stage A reads the stencil.
6. **Device: a uniform set binds to any shader with the same set layout** (Godot's rule; REN-1 had required the same
   shader), and sets keep only the uniforms the shader declares. Shader reflection now reads vertex inputs, so each
   variant takes only the vertex streams it reads.
7. **Two fixes found by the match.** The base set's shadow sampler is Godot's linear comparison sampler (hardware
   PCF), not the nearest one; and the test read `albedo` with an unspecified argument order (the alpha first under
   GCC), now braces.

## Verification

- debug, ci-gcc and ci-clang (warnings as errors): 587 tests. headless: 463. asan and tsan: 417 each.
- The Renderer's GPU tests (68: `SceneRenderer.*` 6, `DeviceResources.*` 5 and the earlier ones) with validation clean
  on Intel RPL-S (Mesa), NVIDIA RTX 3050 and lavapipe.
- The checks (14), the boundary include check, and Godot's header with the origin line on every derived file.
- Not checked: the scene by eye on a display (the owner looks at the end of Phase A, with a test guide).

## Open items for the owner

- **Named values and Godot's tables** (the slice 3 question, explained more simply). The rule asks for a named
  constant for every value with a meaning. Godot's shader code has long tables whose rows are themselves names, for
  example `{"ALBEDO", "albedo"}` (the shader's word and the GLSL it becomes) or `"unshaded"` → `#define MODE_UNSHADED`.
  REN-2 and REN-3 keep those rows as written, like a dictionary, instead of making a constant for each of the hundreds
  of words; every other value in the code is named. Is that reading of the rule fine?
- Manual looks wait for the end of Phase A, with the test guide (the owner's request).

## Hours

About 9 hours, over several sessions between 11 and 17 December 2026 (an estimate: the sessions were interrupted by
usage limits):

| Work | Time |
| --- | --- |
| Godot's storage, scene cull, scene shader and Forward+ sources read; the reference scene rendered by Godot | 2.5 h |
| Contract: headers, tests, the reference project | 1.0 h |
| Device additions, storage, scene shader, culling, the passes | 4.0 h |
| The match (two fixes), preset runs, formatting, named values, docs and this note | 1.5 h |
