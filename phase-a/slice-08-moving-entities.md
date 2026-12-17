# Slice 8 · Moving entities

Packages: SIM-2 ([#20](https://github.com/PedroVicente98/RunicEngine/issues/20)), CLI-1
([#17](https://github.com/PedroVicente98/RunicEngine/issues/17)), REN-5
([#258](https://github.com/PedroVicente98/RunicEngine/issues/258)). Slice issue
[#320](https://github.com/PedroVicente98/RunicEngine/issues/320). Done on 17 December 2026, on `phase/a`:

| Package | Commits |
| --- | --- |
| SIM-2 | `3603a66` reviewed and kept |
| REN-5, CLI-1 | `e2a2422` contract, `6e3ec9d` code and RunicClient's `--moving-entities`, `223fd16` measurements |

## What was built

The slice's kind is "Godot replaced": in v4 the presenter lived in GodotBridge; now it is part of Runic::Renderer.

- **SIM-2** (phases, commands, command queue, event flush at barriers) already matched RunicDocs v5 and was kept.
- **Shapes in render cells** (Core's RenderData). The owner kept shape instances in Core (RunicDocs' decisions log,
  10 December). Each shape is now a **render cell** (64 m, an int32 grid from the world's origin, `RenderCell.hpp`)
  plus a float offset inside it. A shape that does not move keeps the same numbers whatever the camera does.
- **REN-5, the presenter.** `SceneRenderer::PresentShapes` applies a frame's shape list straight to the instance
  storage, keyed by `RenderInstanceId`, with no command queue in between:
  - a list already applied is not read;
  - a list whose base was applied is read only at its changed indices;
  - any other list is compared whole by ID, so shapes are made, updated in place or freed.
- **Camera-relative cells.** `CameraSpec::origin` is the camera's 64-bit place. `Render` gives each cell within reach
  one offset, worked out in 64 bits (`CellOffsets`), and adds it to the cell's instances. Nothing is ever rebased.
- **CLI-1** (the Presentation layer, extractor registry, debug-shape extractor and camera) was kept. Its contract now
  names the renderer, not GodotBridge, as the frame's only reader.
- **RunicClient `--moving-entities`** is the runnable result:
  - sixteen walkers patrol squares, steered only by commands (a 20 Hz driver, the Commands phase, the Movement phase);
  - four crates and the ground stand still;
  - the scene stands 20 km from the world's origin, the camera circles it, and everything is drawn from the
    RenderFrame alone.

![The moving entities, 20 km from the world's origin](slice-08-moving-entities.png)

## How to read it

1. `Core/Public/RenderData/RenderCell.hpp`, then `ShapeInstances.hpp` (cell and offset).
2. `Renderer/Public/SceneTypes.hpp` (`CameraSpec::origin`, `ShapePresentStats`) and `SceneRenderer.hpp` (the
   presenter section).
3. `Renderer/Source/Scene/CellOffsets.cpp`, then `SceneRenderer.cpp`: `PresentShapes` and the start of `Render`.
4. `Renderer/Tests/PresenterTests.cpp`: the Done when, test by test.
5. `Programs/RunicClient/MovingEntities.cpp` and `Main.cpp` (the stack), then `DebugSceneLayer.cpp`
   (`PresentNewestFrame`).

## How to run it

```sh
cd RunicEngine
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
./build/debug/bin/RunicClient --moving-entities     # F1: the overlay; the "Debug scene" window shows the presenter
```

## Decisions taken in the slice

1. **The render cell is 64 m** (Spatial's default cell size), the same everywhere and independent of a world's
   simulation cells.
2. **The presenter is a method of `SceneRenderer`.** "Straight into storage" means it writes the instance pool
   directly, through a map from `RenderInstanceId` to instance.
3. **Shapes draw lit**, with one material per color and a unit mesh per kind. A capsule gets its own mesh per diameter
   and height, so it is never scaled into an ellipsoid. That cache grows with each new size; Stage A accepts it.
4. **Instances made with `CreateInstance` lie in cell (0, 0, 0)**, so their transform is relative to the world's
   origin, as it was before this slice.
5. **Debug geometry stays relative to the frame's origin.** It is redrawn every frame anyway.
6. **Out-of-reach cells are culled** before their offset is taken: reach is the far plane plus two cells.

## Verification

| Preset | Tests |
| --- | --- |
| debug | 643 |
| ci-gcc | 643, no warning |
| ci-clang | 645, no warning (it also built the two new Window tests of slice 9) |
| headless | 484 |
| asan, tsan | 436 each |
| shipping | 583 |

The measurements (release build, in Renderer's ARCHITECTURE.md › Measurements):

- a frame of 50,000 unchanged shapes costs 0.24 to 0.36 µs;
- a changed shape costs 12.6 to 14.0 ns (RunicDocs estimated 100 to 200 ns; Godot's path cost 800 to 1,100 ns);
- a 20 km walk sends no instance again, and no frame is slower than 0.9 ms.

## Open items for the owner

- Rendering on a render thread of its own: RunicDocs' Client runtime names one, but no package moves rendering there
  yet.
- RunicDocs' Debug drawing page says debug positions arrive "camera-relative per cell". They are still relative to the
  frame's origin (decision 5 above).

## Hours

About 3 hours on 17 December 2026.
