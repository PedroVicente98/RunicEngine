# Slice 14a · New Godot base

Packages: MATH-2, REN-14 ([#354](https://github.com/PedroVicente98/RunicEngine/issues/354)) and IMP-3
([#355](https://github.com/PedroVicente98/RunicEngine/issues/355)). Done on 28 December 2026, on `phase/b`: MATH-2
`e0ba5f0`; REN-14 `a6a8a40` and `701bf0c`; IMP-3 `a59682d`; RunicDocs `2eabc80`, `6a9c35b` and `b3538e8` (parity
table and port map).

## What was built

Every file Phase A derived from Godot 4.7.2-stable is now on Godot 4.8-stable (6b1d992). The slice's rule (RunicDocs ›
Godot port map › Slice 14a): each Godot file's 4.7.2 to 4.8 diff is ported where Runic took the code it touches; a
file with no change only gets the new origin line; everything not taken is named, with the reason or the slice that
brings it.

- **Runic::Math (MATH-2):** 4.8's math_funcs, rect2 (`intersects_ray` and the rest), aabb, basis and projection
  changes.
- **Runic::Renderer (REN-14):**
  - the scene shader and its includes three-way merged onto 4.8, with its two new includes (bicubic filtering, texture
    streaming); the scene data (the reflection colour, a 2864-byte scene UBO), the instance data, the split shadows'
    bias and fade, LTC as a texture uniform, the DFG texture in R16G16;
  - the shader compiler's stencil and global-buffer defines; the shader language's `no_storage` and `no_editor` hints,
    constants folded through their initializers, booleans and folded integers in vector constructors, unfolded struct
    comparisons; the preprocessor's line continuations;
  - the device: each image binding's texture type checked against the textures a uniform set binds; the graph's
    "textures need layout transitions" trait;
  - the reference images rendered again by Godot 4.8.
- **Runic::Importer (IMP-3):** ASTC 6x6, compression profiles (the ASTC block from the channels), the alpha-test
  coverage of mipmaps, the sRGB curve on half floats, nearest rounding of the packed formats; Godot's `Image::resize`
  ported whole, because 4.8's compressors resize to whole blocks; BC1 and ETC1 without dithering; the import cache's
  format 2.
- **THIRD_PARTY_NOTICES** names 4.8-stable and lists every Godot part in use, by module; the Importer's README gained
  its Origin table.

![The cooked test region in RunicClient, drawn by the renderer on Godot 4.8](slice-14a-cooked.png)

## How to read it

1. RunicDocs › Godot port map › Slice 14a: the files and their packages.
2. `Engine/Presentation/Renderer/ARCHITECTURE.md` › "The 4.7.2 to 4.8 changes (REN-14)": every change of the
   Renderer's Godot files, ported or not taken, with the reason.
3. `Engine/Tools/Importer/ARCHITECTURE.md` › "The 4.7.2 to 4.8 changes (IMP-3)": the same for the Importer.
4. `git show 701bf0c -- Engine/Presentation/Renderer/Source/Shaders/ShaderLanguage.cpp`: the shader language's port,
   hunk by hunk.
5. `Engine/Tools/Importer/Source/Images/ImageResize.cpp`: Godot's resize, the one file ported whole.

## How to run it

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug -E programs.runic_editor_viewports
RUNIC_TEST_REQUIRE_GPU=1 RUNIC_TEST_REQUIRE_VALIDATION=1 ./build/debug/bin/RunicRendererTests --gtest_filter='SceneRenderer.*'
# prints "RUNIC: first lit scene against Godot's image: …% of the pixels within 8/255"
./build/debug/bin/RunicClient --cooked build/debug/runic-cook-test-project/Build/Cooked --cooked-spawn -10,1,10
```

## Decisions taken in the slice (provisional; phase-b/README.md › Open items)

1. **Not taken from 4.8 in REN-14:** Godot's grisu2 float printing (Runic prints the same values); the AMD
   integrated-GPU allocation flag, which only exists in Godot's patch to VMA (the owner chooses).
2. **REN-14 landed as two commits**; MATH-2 as one.
3. **IMP-3 ported `Image::resize` whole**, beyond the diff, since 4.8's compressors call it.
4. **The texture import keeps 4.8's defaults:** the `.runicmeta` has no ASTC profile or alpha-coverage settings yet.
5. **The import cache's format is 2**, so every asset imports once more.

## Verification

All seven presets with the GPU and the validation layer required, one at a time, every test passing and no warning:
debug, ci-gcc and ci-clang 769 each, headless 498, asan and tsan 450 each, shipping 613
(`programs.runic_editor_viewports` aside: it needs an unlocked desktop, phase-b/README.md › Open items). The cooked
test region runs in RunicClient on lavapipe (the screenshot above); the scene match is in Measurements.

## Measurements

| What | Result | Machine |
| --- | --- | --- |
| First lit scene: Runic against Godot 4.8's image | 100.000% of the pixels within 8/255, largest difference 1/255 | lavapipe |
| The same | 99.997% within 8/255 | NVIDIA |
| Godot 4.8's image against its 4.7.2 one | 100% within 8/255, 79.5% identical | lavapipe |
| The test project imported again (IMP-3) | 4 assets imported (format 2); the mesh and the DXT5 texture identical, the two DXT1 textures changed (no dithering) | — |

## Hours

About 6 hours on 28 December 2026.
