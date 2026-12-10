# Slice 0 · Build without Godot

Packages: BUILD-1 ([#6](https://github.com/PedroVicente98/RunicEngine/issues/6)), BUILD-2
([#198](https://github.com/PedroVicente98/RunicEngine/issues/198)), MATH-1
([#203](https://github.com/PedroVicente98/RunicEngine/issues/203)). Done on 10 December 2026, on `phase/a` in the
three code repositories; the RunicDocs changes are on its local `main`, not pushed.

## What was built

- **No Godot anywhere.** RunicEngine lost the `godot` and `godot-cpp` submodules, the libgodot build
  (`cmake/RunicGodot.cmake`, `scripts/godot`), Runic::GodotBridge, Runic::GodotTools, the Godot-based RunicEditor,
  the Godot spike tests and RunicClient's Godot scenes. RunicClient now runs on the entry point with no window
  (a window comes with WIN-1). RunicGame lost its Godot project, the GDExtension and the editor library on godot-cpp;
  both of its executables now build on the Engine alone. RunicPlatform only needed text changes.
- **The standalone catalog.** `cmake/RunicModuleCatalog.cmake` has the 49 rows of the new layout (Math, Spatial, Scene,
  Window, Renderer, Text, UI, Camera, DevOverlay, Online, Importer, PCG, the 11 editor modules, the RunicPlatform
  plugin), and RunicDocs' Engine modules table was replaced to match. The Game table drops GodotBridge and
  GodotTools. `checks.catalog_sync` passes in both repositories.
- **The name review (BUILD-2).** Runic::World is now Runic::Spatial (folder, target, namespace, tests). "Safe point"
  is now the EndOfFrame (Application) and the TickBoundary (Simulation, Core). The Diagnostics layer is now the
  AttachChannel. No inspection provider exists in code yet, so Inspector and Panel arrive with their packages.
- **Runic::Math (MATH-1).** A new module below Core:
  - GLM's types and the functions the Engine uses, under Runic names (`Math.hpp`, including the 64-bit `DVec3`, `DQuat`
    and `DMat3`).
  - AABB, Plane, Frustum, Ray, Rect and Basis, derived from Godot 4.7.2's `core/math` with Godot's header and an origin
    line in each file.
  - Core's `Math.hpp` is gone. `Core::Vec3` became `Math::Vec3` everywhere, and every `glm::` call outside Math became
    its Runic name.
  - A new scan (`checks.repository_math`) fails if any other module includes or names GLM.
  - `THIRD_PARTY_NOTICES.md` and the README's "Third-party code" section carry Godot's notice.
- **Presets and CI.** `debug`, `release`, `headless`, `asan` (ASan+UBSan), `tsan`, `ci-gcc` and `ci-clang`. CI runs both
  sanitizers in place of the Godot job.

## How the code is organized

| Where | What |
| --- | --- |
| `cmake/RunicModuleCatalog.cmake` | The catalog (one row per RunicDocs row) |
| `cmake/checks/MathScan.cmake` | The new math scan; fixture `tests/build/fixtures/scan_tree/math_outside` |
| `Engine/Foundation/Math/` | `Public/Math.hpp` (vocabulary and conventions), `Public/{AABB,Plane,Ray,Frustum,Rect,Basis}.hpp`, `Source/Geometry/` (the Godot-derived algorithms), `Tests/` |
| `Engine/SimulationCore/Spatial/` | The former World module, unchanged except for the name |
| `Engine/Programs/RunicClient/Main.cpp` | The minimal client on the entry point |
| `tests/programs/RunProgramCheck.cmake` | The program-check runner (renamed from `RunGodotCheck.cmake`) |

## How to read it

Start with `Engine/Foundation/Math/Public/Math.hpp`, whose comment lists the conventions. Then read
`Tests/ConventionTests.cpp`, which pins them, and `Public/Basis.hpp`, the one type that stores rows. Then read
`Source/Geometry/Frustum.cpp`, which shows how Godot's plane extraction reads a GLM matrix directly, since both store
columns. `cmake/README.md` is the build's contract: decision 10 (no Godot) and the scans table.

## How to run it

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug        # 480 tests
cmake --preset headless && cmake --build --preset headless && ctest --preset headless  # 442
cmake --preset asan && cmake --build --preset asan && ctest --preset asan           # 398, ASan+UBSan
cmake --preset tsan && cmake --build --preset tsan && ctest --preset tsan           # 398
cmake --preset release && cmake --build --preset release --target RunicMathTests
./build/release/bin/RunicMathTests --gtest_filter='MathBenchmark.*'   # GLM vs Godot's Basis
./build/debug/bin/RunicClient --quit-after 60

cd ../RunicGame   # the submodule pins are still v4's: use the siblings presets
cmake --preset debug-siblings && cmake --build --preset debug-siblings && ctest --preset debug-siblings   # 8
cmake --preset server-only-siblings && cmake --build --preset server-only-siblings && ctest --preset server-only-siblings  # 6
cd ../RunicPlatform && cmake --preset debug-siblings --fresh && cmake --build --preset debug-siblings && ctest --test-dir build/debug-siblings  # 5
```

Benchmark (Release, 10,000 objects, TRS to a 3×4 GPU matrix, three runs): GLM 4.7 to 7.5 ns per object, Godot's Basis
5.9 to 13.3 ns. GLM never costs more, which satisfies MATH-1's "a GLM matrix costs what Godot's does".

## Decisions taken in the slice

1. **The math vocabulary includes the functions, not only the types.** "No other module has math of its own" was read
   as: no module calls GLM. `Math.hpp` therefore forwards `Dot`, `Cross`, `Normalize`, `LookRotation`, `ToMat3` and the
   rest, and the scan enforces it.
2. **Basis stores rows; the matrices store columns.** Godot-derived code keeps `rows[i][j]` unchanged. `ToMat3` and
   `FromMat3` are the only crossing point, and `Basis::kStorage` states the convention in the type.
3. **Frustum takes the clip depth range** (`ClipDepth::MinusOneToOne` or `ZeroToOne`). Godot extracts planes for
   OpenGL's −1..1, while the Vulkan renderer (REN-1) uses 0..1, so both are supported and tested.
4. **The geometry is 32-bit for now.** Spatial keeps its volume math in `DVec3`. A 64-bit AABB waits for a package
   that needs one.
5. **Module contracts of later slices keep their Godot wording until their slice.** The contracts of Client (8),
   Physics (10, 11), Cooker and Assets (12), Spatial (7, 14), and Core and Application (1) still describe v4's Godot
   integration in places. Each slice rewrites its module's contract, so patching them now would be done twice. Code
   comments were changed where they were general (Core, Physics, Spatial).
6. **Pins between the repositories stay at v4's commits until the phase merges.** RunicPlatform and RunicGame pin
   RunicEngine (and the Game pins RunicPlatform) as submodules. Pinning `phase/a` commits now would point CI at
   unpushed commits. Until the pins move, local work uses the siblings presets, and RunicGame's and RunicPlatform's CI
   on `phase/a` builds the old pins.

## Open items for the owner

- **RunicDocs edits made in this slice** (local `main`, not pushed):
  - `52a937b`: the Engine modules table in the standalone layout.
  - `033ee50`: the Game table without GodotBridge and GodotTools, plus the GameClient row.
  
  Both are what the slice's Done when requires (the catalog moves with its RunicDocs table). They wait for your OK
  with the other pushes.
- **`runic.project.json`** (v4's manifest) stays in RunicGame until GAME-1 replaces it with the `.runicproject`.
- **The local `.godot/` folder** in RunicGame (v4's editor cache) is git-ignored and can be deleted.

## Hours

About 5 hours of session time:

| Work | Time |
| --- | --- |
| BUILD-1 in the Engine (removal, catalog, presets, docs) | 2 h |
| BUILD-2 | 0.5 h |
| MATH-1 | 1.5 h |
| RunicPlatform and RunicGame | 1 h |
