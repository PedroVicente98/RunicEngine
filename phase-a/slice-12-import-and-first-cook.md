# Slice 12 · Import and first cook

Packages: ASSET-1 ([#28](https://github.com/PedroVicente98/RunicEngine/issues/28)), COOK-1
([#30](https://github.com/PedroVicente98/RunicEngine/issues/30)) and IMP-1
([#277](https://github.com/PedroVicente98/RunicEngine/issues/277)); CNT-1 moved to slice 9. Slice issue
[#324](https://github.com/PedroVicente98/RunicEngine/issues/324). Done on 17 December 2026, on `stage-a-part-2`, after
slices 13 and 14 (slice 12 waited for your pins: "Latest releases").

Commits, in order:

| Commit | What |
| --- | --- |
| `f80696c` | IMP-1 contract: the Importer's `ARCHITECTURE.md`, five public headers, 31 acceptance tests, the test data (`Tests/Data/make_test_data.py` writes `test_region.glb` and the images) |
| `26a02c3` | IMP-1: the Importer, Godot's Image ported, ten third-party recipes |
| `77827c8` | ASSET-1 reviewed: the AssetId comes from the `.runicmeta`; slices renumbered (COOK-3 45, COOK-4 47) |
| `738a00d` | COOK-1 contract, reworked: the Importer's output and a `.runicscene` in; mirrored placements cooked |
| `72b60a4` | COOK-1: the cook from the import cache and a scene; mirrored, simplified and convex collision |
| `06ecac5` | REN-5 addition: `CreateInstance(mesh, cell, transform)`, an instance in its render cell |
| `f4afd07` | IMP-1: libjpeg-turbo's ExternalProject quiet (CMake policy CMP0225) |
| `d12addc` | COOK-1's programs: `runic-cook`, RunicClient `--cooked`, RunicServer's test on runic-cook's output |

## What was built

The path RunicDocs draws for content without Godot: **Blender → glTF → Importer → `Build/Cache` → Cooker →
`Build/Cooked` → client and server**.

- **IMP-1, Runic::Importer** (new module, `Engine/Tools/Importer`): glTF and GLB meshes (fastgltf 1.0.2; welded and
  ordered with meshoptimizer 1.3) with their collision sources, and PNG and JPEG images (libpng 1.6.59, libjpeg-turbo
  3.2.2) into GPU-compressed textures through Godot 4.7.2's `Image`, ported into Runic types (format tables, mipmaps,
  alpha-edge fixing, normal maps, sRGB; BC1/3/4/5 and ETC2 by etcpak 2.1, BC6H/BC7 by ConvectionKernels, ASTC by
  astc-encoder 5.7.1). Each source gets a `.runicmeta` beside it (JSON through yyjson): its AssetId (given once), its
  content name from its path, and its import settings (collision preset, texture compression and platform, normal
  map, mipmaps). Godot's node suffixes mark collision (`-col`, `-colonly`, `-convcol`, `-convcolonly`, `-rcol`, and
  `$`-forms); a file's preset turns its visual nodes into collision. The cache holds one file per asset with a stamp
  (the importer's version, the source's bytes, the `.runicmeta`'s text): importing again with the same settings writes
  nothing.
- **ASSET-1, Runic::Assets** (reviewed): unchanged code; the contract now says the AssetId comes from the `.runicmeta`
  and the client packages (COOK-4) replace Godot's `.pck`.
- **COOK-1, Runic::Cooker** (reworked from the preview's slice 9, which read Godot's imports): the Cooker reads the
  Importer's `ImportedAsset`s and a scene's placements. `ReadCookScene` reads a `.runicscene` through Runic::Scene: an
  entity with `engine.world_transform` and `engine.render_mesh: {mesh: "<content id>", scale: [x, y, z]}` is a
  placement, its asset loaded from the import cache. **A mirrored placement** (a negative scale) cooks its own
  collision, each triangle turned back to face out, named `…/collision_m1000_1000_1000`. `Simplified` collision goes
  through `meshopt_simplify` (a quarter of the triangles, error within 1% of the mesh's size). A convex hull is a
  warning and the cook goes on without it: Physics has no convex shape yet.
- **REN-5 addition** (Renderer): `SceneRenderer::CreateInstance(mesh, cell, transform)`, so a mesh 8,600 km out is
  drawn at full precision as the presenter's shapes are. The renderer already flipped the winding of a mirroring
  transform (Godot's way); a new test proves it with a back-culled quad.
- **The programs**:
  - `runic-cook --project <folder> [--namespace engine|game]` (new, `Engine/Programs/runic-cook`): imports `Content/`
    into `Build/Cache`, cooks `World/*.runicscene` into `Build/Cooked`. Its `TestProject` places the Importer's test
    region twice, 8,600 km out, once mirrored.
  - RunicClient `--cooked <folder> [--cooked-spawn x,y,z]`: the cooked meshes drawn through the renderer, lit and
    shadowed, each placement in its render cell; the capsule walks on the cooked collision (W A S D, Space, R).
  - RunicServer `--cooked`: unchanged code, now tested on runic-cook's output.

![The cooked test region in RunicClient: the ground, both ramps (the mirrored one facing the original), the capsule](slice-12-cooked.png)

## How the code is organized (reading order)

1. `Engine/Tools/Importer/ARCHITECTURE.md`, then `Public/Importer.hpp` (the import rule) and `Public/RunicMeta.hpp`.
2. `Source/Gltf/GltfImport.cpp`: nodes, suffixes (`RoleOf`), the preset, mirrored node transforms.
3. `Source/Images/` (Godot's Image: `Image.cpp`, `ImageCompress.cpp`, `ImageLoaders.cpp`) — long, but each function
   names its Godot origin.
4. `Source/Cache/` (`CacheFile.hpp`, `ImportedAssets.cpp`, `Importer.cpp`).
5. `Engine/Tools/Cooker/Public/ProjectInput.hpp` and `Source/Inputs/ProjectInput.cpp` (scene to `CookScene`), then
   `Source/Orchestration/Cooker.cpp` (`CollisionInputs`) and `Source/Collision/CollisionCooking.cpp` (mirror,
   simplify, weld).
6. `Engine/Programs/runic-cook/Main.cpp`; RunicClient's `CookedWorld.cpp`, then `DebugSceneLayer.cpp`
   (`CreateCookedMeshes`) and `WalkScene.cpp` (the `cooked` branch of the constructor).

Ready now: the whole path above, with tests at each step. Later: textures drawn (the Renderer takes RGBA8 only, so the
compressed textures are imported and cached but not drawn; one grey material for cooked meshes), the editor placing
imported meshes into a scene, convex collision (Physics), per-node presets, client packages (COOK-4, slice 47), cells
of 64 m and streaming (COOK-3, WORLD-3, slice 45).

## How to run it

```sh
cmake --preset debug && cmake --build --preset debug
ctest --preset debug -R "programs.runic_cook|runic_client_cooked|runic_server_cooked"   # writes build/debug/runic-cook-test-project
./build/debug/bin/RunicClient --cooked build/debug/runic-cook-test-project/Build/Cooked --cooked-spawn -10,1,10
./build/debug/bin/RunicClient --cooked build/debug/runic-cook-test-project/Build/Cooked --cooked-spawn 50,1,10   # on the mirrored copy
./build/debug/bin/runic-cook --project build/debug/runic-cook-test-project --namespace engine
```

To cook your own Blender mesh: make a folder with `Content/<Folder>/<mesh>.glb` and `World/<name>.runicscene` (copy
`Engine/Programs/runic-cook/TestProject/World/test_region.runicscene` and change the mesh's content name, which is the
path in snake case: `Content/Rocks/Big Rock.glb` → `game:rocks/big_rock`), run `runic-cook --project <folder>`, then
`RunicClient --cooked <folder>/Build/Cooked`. Name collision nodes with Godot's suffixes (`Wall-colonly`), or set
`"collision"` in the `.runicmeta` the first import writes.

The test mesh is generated by a script (`Engine/Tools/Importer/Tests/Data/make_test_data.py`), not made in Blender:
Blender here is installed through Steam and I cannot open it. You said you will redo it in Blender if needed.

## Decisions taken (await your review)

- **The placement record**: `engine:render_mesh {mesh, scale}` beside `engine:world_transform`. CORE-4's RenderMesh
  is slice 47's and WorldTransform has no scale, so the scale lives in the record. RunicDocs names no record for this.
- **Convex hulls are a warning**, not a failure, until Physics has a convex shape.
- **Simplification**: a quarter of the triangles, no surface moved by more than 1% of the mesh's size.
- **simdutf 9.5.1** came in as fastgltf's dependency (RunicDocs lists fastgltf, not simdutf); **betsy** (Godot's GPU
  compressor) is not ported: the CPU compressors cover every format.
- **libjpeg-turbo** is built through `ExternalProject_Add` (its CMake refuses `add_subdirectory`), same pinned archive.
- **ASTC of a size that is not a multiple of the block** fails instead of resizing (Godot resizes); a later step.
- **runic-cook is a plain `main`**, not the Engine's entry point: a cook needs no frame loop.
- **The Renderer change** (`CreateInstance` in a cell) is an interface addition outside slice 12's modules, made for
  COOK-1's "renders through the Runic renderer" and reported here.

## Verification

All seven presets with the GPU and the validation layer required, one at a time at `-j 4`: every test passing: debug, ci-gcc and ci-clang 750 each,
headless 495, asan and tsan 447 each, shipping 603. ci-clang prints warnings inside etcpak 2.1's own code
(`ProcessRGB.cpp`: shift overflow, logical-not parentheses); third-party code is never edited, and our code has none.

## Hours

Most of 17 December 2026, across two sessions (a usage-limit pause between them).
