# phase-a/ — Phase A on one branch

This folder exists on the branch `phase/a` (slices 10 to 14 on `stage-a-part-2`, cut from it on 2026-12-17), cut from `main` on 2026-12-10 after the preview (v4's slices 1 to 11)
was merged. Phase A rebuilds the Engine's slices 0 to 14 without Godot (RunicDocs › Architecture › Vertical-slice
roadmap › Phase A), plus the Game track's G1 and G2 on RunicGame's branch of the same name. The owner reviews the
whole phase at its end, through one pull request per repository (`phase/a` → `main`).

Each slice follows the slice pipeline (RunicDocs › Building with Claude Code): each package's contract first (the
module's `ARCHITECTURE.md`, its public headers, its acceptance tests) in its own commit, then the code, then the
checks; every package commit is named after the package (`MATH-1: …`). Every finished slice adds its note here: what
was built, how the code is organized, how to read and run it, the decisions taken and the hours spent.

## Status

| Slice | Packages | Status | Note |
| --- | --- | --- | --- |
| 0 · Build without Godot | BUILD-1, BUILD-2, MATH-1 | Done (10 December 2026) | [slice-00](slice-00-build-without-godot.md) |
| 1 · Window and layers | CORE-1, APP-1, WIN-1 | Done (10 December 2026) | [slice-01](slice-01-window-and-layers.md) |
| G1 · RunicGame on the Engine | GAME-0 (RunicGame) | Done (10 December 2026) | [slice-G1](slice-G1-runicgame-on-the-engine.md) |
| 2 · Render device | REN-1 | Done (10 December 2026) | [slice-02](slice-02-render-device.md) |
| 3 · Shaders | REN-2 | Done (11 December 2026) | [slice-03](slice-03-shaders.md) |
| 4 · First lit scene | REN-3 | Done (17 December 2026) | [slice-04](slice-04-first-lit-scene.md) |
| 5 · Debug drawing and the overlay | CORE-3, REN-4, DEV-1 | Done (17 December 2026) | [slice-05](slice-05-debug-drawing-and-the-overlay.md) |
| 6 · Fixed-step clock | SIM-1, CORE-2, CORE-8, DEV-4 | Done (17 December 2026) | [slice-06](slice-06-fixed-step-clock.md) |
| 7 · ECS and world coordinates | ECS-1, ECS-2, WORLD-1, EVT-1 | Done (17 December 2026) | [slice-07](slice-07-ecs-and-world-coordinates.md) |
| 8 · Moving entities | SIM-2, CLI-1, REN-5 | Done (17 December 2026) | [slice-08](slice-08-moving-entities.md) |
| 9 · Editor shell | EDT-1, EDT-2, CNT-1, SCENE-1 | Done (17 December 2026) | [slice-09](slice-09-editor-shell.md) |
| G2 · RunicGame as a project | GAME-1 (RunicGame) | Done (17 December 2026) | [slice-G2](slice-G2-runicgame-as-a-project.md); owner test: [TESTING.md](TESTING.md) |
| 10 · Physics | PHYS-1, PHYS-2, SIM-8, CLI-2 | Done (17 December 2026) | [slice-10](slice-10-physics.md) |
| 11 · Physics view | PHYS-3, EDT-3 | Done (17 December 2026) | [slice-11](slice-11-physics-view.md) |
| 12 · Import and first cook | ASSET-1, COOK-1, IMP-1 (CNT-1 moved to 9) | Done (17 December 2026) | [slice-12](slice-12-import-and-first-cook.md) |
| 13 · Worker pool | PHYS-4, SIM-3 | Done (17 December 2026) | [slice-13](slice-13-worker-pool.md) |
| 14 · Spatial index | WORLD-2 | Done (17 December 2026) | [slice-14](slice-14-spatial-index.md) |

## Owner's instructions for this phase (2026-12-10)

- Work through the whole phase; the owner reviews it at the end. A session that stops resumes from this table.
- The Engine comes first. Code from the preview stays only where it already matches RunicDocs; anything else is
  rewritten. Rework now is cheaper than later.
- Mirrored placements are built in slice 12 (COOK-1, IMP-1, SCENE-1), not on the preview's Godot code (RunicDocs
  16ebeca).
- The `layout` branches stay as they are; a new layout branch follows the phase.

## Open items for the owner

Collected here as they come up, and repeated in the slice notes.

- Slice 0: RunicDocs `52a937b` and `033ee50` (the Engine and Game module tables) wait on local `main` for your OK to
  push; the submodule pins in RunicPlatform and RunicGame move when the phase merges; RunicGame's
  `runic.project.json` stays until GAME-1.
- Slice 1: the window library is SDL3 (your RunicDocs branch `docs/window-sdl3`, not merged yet); my local RunicDocs
  `c6ffe6f` puts its wording into the Engine modules table, which will conflict with your branch on merge. The
  threading design's P1, P2 and P4 are adopted provisionally (the artifact "Runic Desenho de threads").
- Slice 2: look at RunicClient's triangle on your display (not checked visually by me). CI now installs lavapipe and
  the validation layer, and requires them for the GPU tests.
- Slice 3: whether Godot's tables (built-ins, keywords, render modes) may keep their literal names as data rows under
  the named-values rule; RunicClient's triangle by eye.
- Slice 4: the same named-values question for the scene shader's tables (explained simply in the slice note); the
  first lit scene by eye at the end of the phase, with the test guide.
- Slice 5: debug text uses font8x8's bitmap glyphs until UI-2's MSDF labels (slice 20), or another way?; whether CI
  runs the new `shipping` preset; the debug scene and the overlay by eye with the test guide.
- Slice 6: yyjson 0.12.0 as the settings files' JSON library (RunicDocs names none) and Tracy 0.15.0's pin, both to be
  added to RunicDocs' libraries with your yes; the CPU timeline's recording placed in Core rather than DevOverlay
  (DEV-4's row), so headless servers record zones too; the Trace window and `--tracy` by eye with the test guide.
- Slice 8: a render thread of its own (no package moves rendering there yet); debug geometry stays relative to the
  frame's origin while RunicDocs' Debug drawing page says per cell.
- Slice 7: WORLD-1's preview decisions (cell and sector sizes, the origin, "exact", InstanceId 0) and a
  `Core::kIdentityRotation`, as in the slice note.
- Slice 10: `Window::KeyName` for showing a key's name in the player's layout (an interface change for Window).
- Slice 11: Scene, a way to mark a component as made at run time and never saved (the editor's physics bodies).
- Slice 12: the `engine:render_mesh {mesh, scale}` placement record; convex collision a warning until Physics has a
  convex shape; simplification parameters; simdutf 9.5.1 (fastgltf's) and libjpeg-turbo through ExternalProject;
  betsy not ported; ASTC of odd sizes fails instead of resizing; textures imported but not drawn (the Renderer takes
  RGBA8); the Renderer's new `CreateInstance(mesh, cell, transform)`; the test mesh by script, not Blender.
- Pushes: `main` in the four repositories (the preview merges of 2026-12-10) and every `phase/a` branch are local
  only; nothing is pushed without your OK.
